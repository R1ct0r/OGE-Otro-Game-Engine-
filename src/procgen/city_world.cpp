#include "procgen/city_world.hpp"

#include <algorithm>
#include <cmath>

namespace oge {

CityWorld::CityWorld(const CitySettings& settings, std::shared_ptr<const AssetKit> kit)
    : live_(settings), applied_(settings), kit_(kit ? std::move(kit) : GetAssetKit(nullptr, nullptr)), plan_(std::make_shared<const CityPlan>(settings)), traffic_(*plan_, *kit_) {
    ClampCitySettings(live_);
    hour_ = live_.hour;
    const int n = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 3, 2, 5);
    for (int i = 0; i < n; ++i) threads_.emplace_back([this] { Worker(); });
}

CityWorld::~CityWorld() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    for (auto& t : threads_) t.join();
}

void CityWorld::ApplyLive(const CitySettings& settings) {
    if (settings == applied_) return;
    applied_ = live_ = settings;
    ClampCitySettings(live_);
    hour_ = live_.hour;
}

void CityWorld::Worker() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (true) {
        wake_.wait(lock, [&] { return stop_ || !queue_.empty(); });
        if (stop_) return;
        const auto best = std::min_element(queue_.begin(), queue_.end(), [](const Job& a, const Job& b) { return a.priority < b.priority; });
        const Job job = *best;
        *best = queue_.back();
        queue_.pop_back();
        const auto it = map_.find(job.key);
        if ((it != map_.end() && (it->second.data->full || !job.full)) || !running_.insert(job.key).second) continue;
        lock.unlock();
        auto cell = BuildCityCell(*plan_, job.i, job.j, job.full, *kit_);
        lock.lock();
        map_[job.key] = {std::move(cell), frame_};
        running_.erase(job.key);
        done_.notify_all();
    }
}

bool CityWorld::Busy() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return !queue_.empty() || !running_.empty();
}

std::shared_ptr<const CityCell> CityWorld::Cell(int i, int j) {
    const uint64_t key = KeyOf(i, j);
    std::unique_lock<std::mutex> lock(mutex_);
    while (true) {
        const auto it = map_.find(key);
        if (it != map_.end() && it->second.data->full) {
            it->second.lastUsed = frame_;
            return it->second.data;
        }
        if (running_.insert(key).second) {
            lock.unlock();
            auto cell = BuildCityCell(*plan_, i, j, true, *kit_);
            lock.lock();
            map_[key] = {std::move(cell), frame_};
            running_.erase(key);
            done_.notify_all();
        } else {
            done_.wait(lock);
        }
    }
}

void CityWorld::CollectSolids(const glm::vec2& lo, const glm::vec2& hi, std::vector<glm::vec3>& out) {
    const float m = plan_->Settings().blockSize;
    std::unordered_set<uint64_t> seen;
    for (float y = lo.y - m * 0.5f; y < hi.y + m; y += m * 0.5f) {
        for (float x = lo.x - m * 0.5f; x < hi.x + m; x += m * 0.5f) {
            const glm::ivec2 c = plan_->Locate({x, y});
            if (!seen.insert(KeyOf(c.x, c.y)).second) continue;
            const auto cell = Cell(c.x, c.y);
            const auto& t = cell->solids;
            for (size_t i = 0; i + 2 < t.size(); i += 3) {
                const glm::vec2 a(glm::min(glm::min(t[i], t[i + 1]), t[i + 2])), b(glm::max(glm::max(t[i], t[i + 1]), t[i + 2]));
                if (a.x < hi.x && a.y < hi.y && b.x >= lo.x && b.y >= lo.y) out.insert(out.end(), {t[i], t[i + 1], t[i + 2]});
            }
        }
    }
}

void CityWorld::Update(const glm::vec3& eye, const glm::vec3& look, float viewDistance, float dt, bool playing) {
    eye_ = eye;
    if (glm::length(glm::vec2(look)) > 1e-4f) look_ = glm::normalize(glm::vec2(look));
    if (playing_ && !playing) traffic_.Clear();
    playing_ = playing;
    if (playing) {
        signalTime_ += dt;
        if (live_.hourAuto) hour_ = std::fmod(hour_ + dt * 24.0f / (live_.dayMinutes * 60.0f), 24.0f);
        live_.hour = hour_;
    } else {
        hour_ = live_.hour = applied_.hour;
    }
    const CitySettings& s = plan_->Settings();
    const glm::ivec2 here = plan_->Locate(glm::vec2(eye));
    const int r = static_cast<int>(std::ceil(viewDistance / s.blockSize)) + 1;
    std::lock_guard<std::mutex> lock(mutex_);
    ++frame_;
    cells_.clear();
    wanted_.clear();
    for (int j = here.y - r; j <= here.y + r; ++j) {
        for (int i = here.x - r; i <= here.x + r; ++i) {
            // Also the neighbours: they draw the other half of the last street
            const bool used = plan_->Active(i, j, playing) || plan_->Active(i + 1, j, playing) || plan_->Active(i - 1, j, playing) || plan_->Active(i, j + 1, playing) ||
                              plan_->Active(i, j - 1, playing) || plan_->Active(i + 1, j + 1, playing) || plan_->Active(i - 1, j + 1, playing) || plan_->Active(i + 1, j - 1, playing) ||
                              plan_->Active(i - 1, j - 1, playing);
            if (!used || (!playing && s.infinite && !plan_->Active(i, j, false))) continue;
            const glm::vec2 c = 0.5f * (plan_->Node(i, j) + plan_->Node(i + 1, j + 1));
            const float d = std::max(glm::distance(c, glm::vec2(eye)) - s.blockSize * 0.72f, 0.0f);
            if (d > viewDistance) continue;
            const uint64_t key = KeyOf(i, j);
            const bool full = d < kCityDetailDistance + 30.0f;
            const auto it = map_.find(key);
            if (it != map_.end()) {
                it->second.lastUsed = frame_;
                cells_.push_back(it->second.data);
            }
            if ((it == map_.end() || (full && !it->second.data->full)) && !running_.count(key)) wanted_.push_back({key, i, j, full, it == map_.end() ? d : d + 60.0f});
        }
    }
    queue_.swap(wanted_);
    if (!queue_.empty()) wake_.notify_all();
    if (frame_ % 240 == 0) std::erase_if(map_, [&](const auto& e) { return frame_ - e.second.lastUsed > 900; });
}

void CityWorld::UpdateLife(float dt, const std::vector<CityObstacle>& obstacles) {
    if (playing_) traffic_.Update(dt, signalTime_, live_, eye_, look_, obstacles);
}

} // namespace oge
