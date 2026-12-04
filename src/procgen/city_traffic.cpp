#include "procgen/city_traffic.hpp"

#include <algorithm>
#include <cmath>

namespace oge {

using namespace procgen;
using V2 = glm::vec2;
using V3 = glm::vec3;

namespace {

constexpr float kReach = 185.0f;        // Cars live inside this radius
constexpr float kPeopleReach = 95.0f;
constexpr float kStopLine = 5.9f;       // From the crossing to where the first car stops

V2 LeftOf(const V2& d) { return {-d.y, d.x}; }

V2 Curve(const std::array<V2, 4>& c, float t) {
    const float u = 1.0f - t;
    return c[0] * (u * u * u) + c[1] * (3.0f * u * u * t) + c[2] * (3.0f * u * t * t) + c[3] * (t * t * t);
}

float CurveLength(const std::array<V2, 4>& c) {
    float l = 0.0f;
    V2 p = c[0];
    for (int i = 1; i <= 8; ++i) {
        const V2 q = Curve(c, static_cast<float>(i) / 8.0f);
        l += glm::distance(p, q);
        p = q;
    }
    return l;
}

bool Conflict(const std::array<V2, 4>& a, const std::array<V2, 4>& b) {
    if (glm::distance(a[0], b[0]) < 1.0f && glm::distance(a[3], b[3]) > 4.0f) return false; // Same lane, they follow each other
    for (int i = 0; i <= 8; ++i) {
        const V2 p = Curve(a, static_cast<float>(i) / 8.0f);
        for (int k = 0; k <= 8; ++k) {
            if (glm::distance(p, Curve(b, static_cast<float>(k) / 8.0f)) < 2.5f) return true;
        }
    }
    return false;
}

float HalfLength(const CityCar& c) { return CityVehicleModelOf(c.type).half.x; }

} // namespace

// ---------------------------------------------------------------------------------------------------------------- Cars

CityTraffic::Street CityTraffic::StreetOf(int i, int j, int dir) const {
    const glm::ivec2 n = CityStep(dir);
    Street s;
    const V2 a = plan_.Node(i, j), b = plan_.Node(i + n.x, j + n.y);
    const float l = glm::distance(a, b);
    s.d = (b - a) / l;
    const float t0 = plan_.ArmStart(i, j, dir), t1 = plan_.ArmStart(i + n.x, j + n.y, dir + 2);
    s.a = a + s.d * t0;
    s.length = std::max(l - t0 - t1, 4.0f);
    s.lanes = plan_.Lanes(i, j, dir);
    return s;
}

V2 CityTraffic::LanePoint(const Street& st, int lane, float s) const { return st.a + st.d * s - LeftOf(st.d) * st.lane[lane]; }

void CityTraffic::ChooseTurn(CityCar& c) {
    const glm::ivec2 step = CityStep(c.dir);
    const int ni = c.i + step.x, nj = c.j + step.y;
    int options[3], n = 0;
    const bool avenue = plan_.Lanes(c.i, c.j, c.dir) == 2, heavy = c.type == CityVehicle::Bus || c.type == CityVehicle::Truck;
    for (int t : {0, 1, 3}) { // Ahead, left, right
        if (!plan_.HasRoad(ni, nj, c.dir + t)) continue;
        if (avenue && ((t == 1 && c.lane == 1) || (t == 3 && c.lane == 0))) continue; // Each lane has its turns
        if (heavy && t != 0 && plan_.Lanes(ni, nj, c.dir + t) == 1) continue;
        options[n++] = t;
    }
    if (n == 0) {
        for (int t : {0, 3, 1, 2}) {
            if (n == 0 && plan_.HasRoad(ni, nj, c.dir + t)) options[n++] = t;
        }
    }
    int turn = n > 0 ? options[rng_.Int(n)] : 2;
    if (n > 1 && options[0] == 0 && rng_.F() < 0.45f) turn = 0;
    c.nextDir = (c.dir + turn) & 3;
    const int lanes = plan_.Lanes(ni, nj, c.nextDir);
    c.nextLane = lanes == 1 ? 0 : turn == 0 ? (avenue ? c.lane : rng_.Int(2)) : turn == 3 ? 1 : 0;
    c.blinker = turn == 1 ? 1 : turn == 3 ? -1 : 0;
    const Street from = StreetOf(c.i, c.j, c.dir), to = StreetOf(ni, nj, c.nextDir);
    const V2 a = LanePoint(from, c.lane, from.length), b = LanePoint(to, c.nextLane, 0.0f);
    const float k = glm::distance(a, b) * (turn == 0 ? 0.35f : 0.52f);
    c.curve = {a, a + from.d * k, b - to.d * k, b};
}

void CityTraffic::PlaceCar(CityCar& c, float dt) {
    const float L = CityVehicleModelOf(c.type).wheelBase;
    auto at = [&](float s) { // Point of the way at s, also before and after this piece
        if (c.turning) {
            if (s < 0.0f) return c.curve[0] + glm::normalize(c.curve[0] - c.curve[1]) * -s;
            if (s > c.length) return c.curve[3] + glm::normalize(c.curve[3] - c.curve[2]) * (s - c.length);
            return Curve(c.curve, s / c.length);
        }
        const Street st = StreetOf(c.i, c.j, c.dir);
        if (s > st.length) {
            const float l = CurveLength(c.curve);
            return Curve(c.curve, std::min((s - st.length) / std::max(l, 0.1f), 1.0f));
        }
        return LanePoint(st, c.lane, s);
    };
    const V2 front = at(c.s + L * 0.5f);
    // The rear wheels follow the front ones
    const V2 axle = c.age > 0.0f ? V2(c.pos) - c.heading * (L * 0.5f) : at(c.s - L * 0.5f);
    const V2 to = front - axle;
    const V2 h = glm::length(to) > 0.01f ? glm::normalize(to) : c.heading;
    const float bend = c.heading.x * h.y - c.heading.y * h.x;
    const float want = dt > 0.0f && c.speed > 0.3f ? std::atan(std::clamp(bend / std::max(c.speed * dt, 1e-3f) * L, -0.8f, 0.8f)) : c.steer;
    c.steer += (want - c.steer) * std::min(dt * 6.0f, 1.0f);
    c.heading = h;
    const V2 p = front - h * (L * 0.5f);
    const float zf = plan_.StreetHeight(p + h * (L * 0.5f)), zr = plan_.StreetHeight(p - h * (L * 0.5f));
    c.pos = V3(p, 0.5f * (zf + zr));
    c.pitch = std::atan2(zf - zr, L);
}

bool CityTraffic::MayEnter(const CityCar& c, float signalTime, const CitySettings& live, float gapToLine) const {
    const glm::ivec2 step = CityStep(c.dir);
    const int ni = c.i + step.x, nj = c.j + step.y;
    const bool lights = live.trafficLights && plan_.HasSignals(ni, nj);
    if (lights) {
        const int state = CitySignalState(signalTime, live.greenSeconds, plan_.SignalOffset(ni, nj), c.dir & 1);
        if (state == 0 || (state == 1 && gapToLine > c.speed * c.speed / 7.0f)) return false;
    }
    const float mine = HalfLength(c);
    for (const CityCar& o : cars_) {
        if (o.id == c.id) continue;
        const glm::ivec2 os = CityStep(o.dir);
        const bool here = o.i + os.x == ni && o.j + os.y == nj;
        if (here && (o.turning || o.granted)) {
            const bool sameLane = o.i == c.i && o.j == c.j && o.lane == c.lane;
            if (!sameLane && Conflict(c.curve, o.curve)) return false;
            if (o.nextDir == c.nextDir && o.nextLane == c.nextLane && o.speed < 2.0f) return false; // It still has to find room
        } else if (here && !lights && o.waited > 5.0f && o.waited > c.waited + 2.0f && Conflict(c.curve, o.curve)) {
            return false; // Somebody has been waiting for longer
        }
        // Room on the other side
        if (!o.turning && o.i == ni && o.j == nj && o.dir == c.nextDir && o.lane == c.nextLane && o.s - HalfLength(o) < 2.0f * mine + 3.0f && o.speed < 3.5f) return false;
    }
    for (const CityPerson& p : people_) { // Somebody is crossing there
        if (p.onRoad && p.node == glm::ivec2(ni, nj) && glm::distance(V2(p.pos), c.curve[0]) < 9.0f) return false;
    }
    return true;
}

void CityTraffic::DriveCar(CityCar& c, float dt, float signalTime, const CitySettings& live, const std::vector<CityObstacle>& obstacles) {
    const float half = HalfLength(c);
    const bool heavy = c.type == CityVehicle::Bus || c.type == CityVehicle::Truck;
    const bool avenue = plan_.Lanes(c.i, c.j, c.dir) == 2;
    float desired = (avenue ? 13.0f : 9.5f) * live.trafficSpeed * (0.88f + 0.24f * static_cast<float>(c.seed & 255u) / 255.0f) * (heavy ? 0.82f : 1.0f);
    const bool straight = c.nextDir == c.dir;
    const float through = straight ? desired : std::min(desired, heavy ? 4.2f : 5.6f);
    if (c.turning) desired = through;

    float gap = 1e6f, lead = desired; // Closest thing ahead and its speed
    auto consider = [&](float g, float v) {
        if (g < gap) {
            gap = g;
            lead = v;
        }
    };
    const glm::ivec2 step = CityStep(c.dir);
    const int ni = c.i + step.x, nj = c.j + step.y;
    for (const CityCar& o : cars_) {
        if (o.id == c.id) continue;
        const bool sameRoad = o.i == c.i && o.j == c.j && o.dir == c.dir && o.lane == c.lane;
        const float room = half + HalfLength(o);
        if (sameRoad && o.turning == c.turning && (!c.turning || o.nextDir == c.nextDir)) {
            if (o.s > c.s || (o.s == c.s && o.id > c.id)) consider(o.s - c.s - room, o.speed);
        } else if (sameRoad && o.turning && !c.turning) {
            consider(c.length - c.s + o.s - room, o.speed);
        } else if (!o.turning && o.i == ni && o.j == nj && o.dir == c.nextDir && o.lane == c.nextLane && (c.turning || c.granted)) {
            consider(c.length - c.s + (c.turning ? 0.0f : CurveLength(c.curve)) + o.s - room, o.speed);
        }
    }
    float brakeFor = 0.0f;
    if (!c.turning) {
        const float line = c.length - kStopLine - half - c.s;
        const float reach = c.speed * c.speed / 5.0f + 5.0f;
        if (!c.granted && line < reach && line > -kStopLine) c.granted = MayEnter(c, signalTime, live, line);
        if (c.granted && c.speed < 0.4f && line > 0.0f && c.waited > 1.0f) c.granted = MayEnter(c, signalTime, live, line); // Stuck before the line: let others go first
        if (!c.granted) consider(std::max(line, 0.02f) + 1.6f, 0.0f); // A stopped car at the line
        if (!straight) { // Slow down before turning
            const float left = std::max(c.length - c.s, 0.0f);
            desired = std::min(desired, std::sqrt(through * through + 2.0f * 1.8f * left));
        }
    }
    bool person = false;
    auto avoid = [&](const V3& p, float r, bool isPlayer) {
        const V2 d = V2(p) - V2(c.pos);
        const float x = glm::dot(d, c.heading), y = glm::dot(d, LeftOf(c.heading)) - 0.5f * std::tan(c.steer) / CityVehicleModelOf(c.type).wheelBase * x * x;
        if (x < half * 0.6f || x > half + 22.0f || std::abs(y) > CityVehicleModelOf(c.type).half.y + r + 0.25f || std::abs(p.z - c.pos.z - 0.8f) > 2.2f) return;
        consider(std::max(x - half - r - 0.4f, 0.02f), 0.0f);
        if (x - half - r < 6.0f && isPlayer) person = true;
    };
    for (const CityObstacle& o : obstacles) avoid(o.pos, o.radius, o.player);
    for (const CityPerson& p : people_) {
        if (p.onRoad) avoid(p.pos, 0.35f, false);
    }

    // Intelligent Driver Model
    constexpr float kA = 2.4f, kB = 3.2f, kGap = 1.8f, kHeadway = 1.05f;
    const float want = kGap + std::max(0.0f, c.speed * kHeadway + c.speed * (c.speed - lead) / (2.0f * std::sqrt(kA * kB)));
    const float free = std::pow(c.speed / std::max(desired, 0.5f), 4.0f);
    float a = kA * (heavy ? 0.6f : 1.0f) * (1.0f - free - (want / std::max(gap, 0.3f)) * (want / std::max(gap, 0.3f)));
    a = std::clamp(a, gap < 4.0f ? -12.0f : -7.5f, kA);
    c.accel += (a - c.accel) * std::min(dt * 8.0f, 1.0f);
    brakeFor = c.accel;
    c.braking = brakeFor < -0.7f || c.speed < 0.15f;
    float move = std::max(c.speed + a * dt, 0.0f);
    if (gap < 0.25f) move = 0.0f;
    c.speed = move;
    c.waited = c.speed < 0.4f ? c.waited + dt : 0.0f;
    c.blocked = person && c.speed < 0.6f ? c.blocked + dt : 0.0f;
    c.horn = std::max(c.horn - dt, 0.0f);
    if (c.blocked > 1.6f) {
        c.horn = 0.45f;
        c.blocked = -2.5f - 3.0f * rng_.F();
    }
    c.s += c.speed * dt;
    c.rolled += c.speed * dt;
    if (c.s >= c.length) {
        c.s -= c.length;
        if (!c.turning) {
            c.turning = true;
            c.length = std::max(CurveLength(c.curve), 0.5f);
        } else {
            c.turning = c.granted = false;
            c.i = ni;
            c.j = nj;
            c.dir = c.nextDir;
            c.lane = c.nextLane;
            c.length = StreetOf(c.i, c.j, c.dir).length;
            ChooseTurn(c);
        }
    }
    PlaceCar(c, dt);
    c.age += dt;
}

void CityTraffic::SpawnCar(const V3& eye, const V2& look, bool anywhere) {
    const glm::ivec2 here = plan_.Locate(V2(eye));
    const int r = static_cast<int>(kReach / plan_.Settings().blockSize) + 1;
    CityCar c;
    c.i = here.x + rng_.Int(2 * r + 1) - r;
    c.j = here.y + rng_.Int(2 * r + 1) - r;
    c.dir = rng_.Int(4);
    if (!plan_.HasRoad(c.i, c.j, c.dir)) return;
    const Street st = StreetOf(c.i, c.j, c.dir);
    if (st.lanes == 1 && rng_.F() < 0.45f) return; // Avenues carry more traffic
    c.lane = rng_.Int(st.lanes);
    c.s = rng_.Range(4.0f, std::max(st.length - 14.0f, 5.0f));
    c.length = st.length;
    const V2 p = LanePoint(st, c.lane, c.s);
    const float dist = glm::distance(p, V2(eye));
    const bool seen = dist > 1.0f && glm::dot((p - V2(eye)) / dist, look) > 0.35f;
    if (dist > kReach - 12.0f || dist < (anywhere ? 14.0f : seen ? 120.0f : 45.0f)) return;

    const CityDistrict d = plan_.District(c.i, c.j);
    const uint32_t pick = rng_.Next() % 100u;
    const bool poor = d == CityDistrict::Humble || d == CityDistrict::Industrial || d == CityDistrict::OldTown, centre = d == CityDistrict::Downtown || d == CityDistrict::Entertainment || d == CityDistrict::Shopping;
    using T = CityVehicle;
    if (st.lanes == 2 && pick < 5) c.type = T::Bus;
    else if (st.lanes == 2 && pick < (d == CityDistrict::Industrial ? 24u : 9u)) c.type = T::Truck;
    else if (pick < (centre ? 24u : 13u)) c.type = T::Taxi;
    else if (pick < (centre ? 28u : 17u)) c.type = T::Police;
    else {
        static const T kPoor[8] = {T::Classic, T::Pickup, T::Hatchback, T::Van, T::Muscle, T::Sedan, T::Classic, T::Pickup};
        static const T kRich[8] = {T::Sedan, T::Suv, T::Coupe, T::Sedan, T::Hatchback, T::Suv, T::Muscle, T::Van};
        c.type = (poor ? kPoor : kRich)[rng_.Int(8)];
    }
    const float half = HalfLength(c);
    for (const CityCar& o : cars_) {
        if (glm::distance(V2(o.pos), p) < half + HalfLength(o) + 5.0f) return;
    }
    c.id = nextId_++;
    c.seed = rng_.Next();
    c.speed = 7.0f;
    ChooseTurn(c);
    c.heading = st.d;
    PlaceCar(c, 0.0f);
    c.age = anywhere ? 2.0f : 0.001f;
    cars_.push_back(c);
}

// -------------------------------------------------------------------------------------------------------------- People

V2 CityTraffic::Corner(const CityBlock& b, int k) const { return glm::mix(b.curb[static_cast<size_t>(k & 3)], b.lot[static_cast<size_t>(k & 3)], 0.72f); }

void CityTraffic::NextCorner(CityPerson& p) {
    // Arrived at a corner: around the block, or straight on across the street
    const int k = p.corner, crossed = p.turn > 0 ? k : (k + 3) & 3;
    const CityBlock b = plan_.Block(p.i, p.j);
    static const glm::ivec2 kAcross[4] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
    const glm::ivec2 other(p.i + kAcross[crossed].x, p.j + kAcross[crossed].y);
    p.wayAt = 0;
    p.crossAxis = -1;
    if (rng_.F() < 0.55f && plan_.Active(other.x, other.y)) {
        const CityBlock o = plan_.Block(other.x, other.y);
        const int ok = p.turn > 0 ? (k + 3) & 3 : (k + 1) & 3;
        const V2 to = Corner(o, ok);
        static const glm::ivec2 kCorner[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        p.node = glm::ivec2(p.i, p.j) + kCorner[k];
        const bool road = b.road[static_cast<size_t>(crossed)];
        if (road) { // By the crosswalk
            const int dir = p.turn > 0 ? k : (k + 1) & 3;
            const glm::ivec2 s = CityStep(dir);
            const V2 n = plan_.Node(p.node.x, p.node.y), d = glm::normalize(plan_.Node(p.node.x + s.x, p.node.y + s.y) - n);
            const V2 c = n + d * (plan_.ArmStart(p.node.x, p.node.y, dir) + 2.2f);
            const V2 side = LeftOf(d) * (glm::dot(LeftOf(d), V2(p.pos) - c) > 0.0f ? 1.0f : -1.0f);
            const float h = plan_.HalfWidth(p.node.x, p.node.y, dir) + 0.7f;
            p.way = {c + side * h, c - side * h, to, to};
            p.crossAxis = dir & 1;
            p.wayCount = 3;
        } else {
            p.way[0] = to;
            p.wayCount = 1;
        }
        p.i = other.x;
        p.j = other.y;
        p.corner = ok;
        p.waiting = road;
        return;
    }
    p.corner = (k + (p.turn > 0 ? 1 : 3)) & 3;
    p.way[0] = Corner(b, p.corner);
    p.wayCount = 1;
}

void CityTraffic::SpawnPerson(const V3& eye, const V2& look, bool anywhere) {
    const glm::ivec2 here = plan_.Locate(V2(eye));
    CityPerson p;
    p.i = here.x + rng_.Int(5) - 2;
    p.j = here.y + rng_.Int(5) - 2;
    if (!plan_.Active(p.i, p.j)) return;
    const CityDistrict d = plan_.District(p.i, p.j);
    const float busy = d == CityDistrict::Suburb ? 0.25f : d == CityDistrict::Industrial ? 0.2f : d == CityDistrict::Humble ? 0.5f : 1.0f;
    if (rng_.F() > busy) return;
    const CityBlock b = plan_.Block(p.i, p.j);
    const int k = rng_.Int(4);
    p.turn = rng_.F() < 0.5f ? 1 : -1;
    const V2 q = glm::mix(Corner(b, k), Corner(b, k + 1), rng_.Range(0.05f, 0.95f));
    const float dist = glm::distance(q, V2(eye));
    const bool seen = dist > 0.5f && glm::dot((q - V2(eye)) / dist, look) > 0.3f;
    if (dist > kPeopleReach - 8.0f || dist < (anywhere ? 4.0f : seen ? 62.0f : 22.0f)) return;
    p.corner = p.turn > 0 ? (k + 1) & 3 : k;
    p.way[0] = Corner(b, p.corner);
    p.wayCount = 1;
    p.id = nextId_++;
    p.seed = rng_.Next();
    p.speed = rng_.Range(1.05f, 1.6f);
    p.phase = rng_.Range(0.0f, 6.28f);
    p.pos = V3(q, plan_.StreetHeight(q) + kCityCurb);
    p.heading = glm::normalize(p.way[0] - q + V2(1e-4f, 0.0f));
    p.age = anywhere ? 2.0f : 0.001f;
    people_.push_back(p);
}

void CityTraffic::Walk(CityPerson& p, float dt, float signalTime, const CitySettings& live, const std::vector<CityObstacle>& obstacles) {
    const V2 own = V2(p.pos) - p.push;
    // Personal lane: people do not walk in a single file
    const float off = (static_cast<float>((p.seed >> 9) & 63u) / 63.0f - 0.5f) * 0.9f;
    V2 target = p.way[static_cast<size_t>(p.wayAt)];
    const V2 to = target - own;
    const float dist = glm::length(to);
    float want = p.speed;
    if (p.waiting && p.wayAt == 1) { // At the kerb
        bool free = true;
        if (live.trafficLights && plan_.HasSignals(p.node.x, p.node.y)) {
            const int o = plan_.SignalOffset(p.node.x, p.node.y);
            const float need = dist / p.speed + 0.5f;
            free = CitySignalState(signalTime, live.greenSeconds, o, p.crossAxis) == 0 && (need > live.greenSeconds || CitySignalState(signalTime + need, live.greenSeconds, o, p.crossAxis) == 0);
        }
        const V2 mid = (own + target) * 0.5f;
        for (const CityCar& c : cars_) {
            const V2 d = mid - V2(c.pos);
            const float ahead = glm::dot(d, c.heading);
            if (ahead > -3.0f && ahead < 5.0f + c.speed * 2.2f && std::abs(glm::dot(d, LeftOf(c.heading))) < 7.0f && (c.speed > 0.8f || ahead < 5.0f)) free = false;
        }
        if (free) p.waiting = false;
        else want = 0.0f;
    }
    p.onRoad = p.crossAxis >= 0 && p.wayAt == 1 && !p.waiting;
    if (p.onRoad) want *= 1.25f;
    for (const CityPerson& o : people_) { // Slower behind somebody
        if (o.id == p.id) continue;
        const V2 d = V2(o.pos) - V2(p.pos);
        if (glm::dot(d, d) < 0.8f && glm::dot(d, p.heading) > 0.2f && glm::dot(o.heading, p.heading) > 0.3f) want = std::min(want, o.speed * 0.7f);
    }
    p.moving += (want - p.moving) * std::min(dt * 5.0f, 1.0f);
    V2 dir = dist > 0.01f ? to / dist : p.heading;
    const V2 walk = own + dir * std::min(p.moving * dt, dist);
    const V2 turned = p.heading + (dir - p.heading) * std::min(dt * 6.0f, 1.0f);
    if (glm::length(turned) > 0.05f) p.heading = glm::normalize(turned);
    else p.heading = LeftOf(p.heading);

    V2 push = LeftOf(dir) * (p.onRoad || p.wayCount > 1 ? 0.3f * off : off);
    for (const CityObstacle& o : obstacles) { // Step aside
        const V2 d = walk + push - V2(o.pos);
        const float l = glm::length(d), room = o.radius + 0.42f;
        if (l < room && std::abs(o.pos.z - p.pos.z - 0.9f) < 1.6f) push += (l > 0.02f ? d / l : LeftOf(p.heading)) * (room - l);
    }
    p.push += (push - p.push) * std::min(dt * 9.0f, 1.0f);
    const V2 q = walk + p.push;
    float inside = 0.0f;
    plan_.Covered(q, inside);
    const float z = plan_.StreetHeight(q) + (inside > 0.0f ? kCityCurb : 0.0f);
    p.pos = V3(q, p.pos.z + (z - p.pos.z) * std::min(dt * 12.0f, 1.0f));
    p.phase += p.moving * dt * 4.4f;
    p.age += dt;
    if (dist < 0.25f + p.moving * dt) {
        if (++p.wayAt >= p.wayCount) NextCorner(p);
    }
}

// -------------------------------------------------------------------------------------------------------------- Update

void CityTraffic::Update(float dt, float signalTime, const CitySettings& live, const V3& eye, const V2& look, const std::vector<CityObstacle>& obstacles) {
    dt = std::clamp(dt, 0.0f, 0.1f);
    float center = 0.0f;
    const glm::ivec2 here = plan_.Locate(V2(eye));
    const CityDistrict d = plan_.District(here.x, here.y, &center);
    static const float kBusy[kCityDistrictCount] = {0.45f, 0.65f, 0.8f, 1.0f, 0.95f, 1.2f, 0.7f, 1.15f};
    // Fewer people and cars late at night, except where the night is the business
    const float h = live.hour, night = Smooth(6.0f, 8.0f, h) * Smooth(24.5f, 21.5f, h);
    const float clock = Lerp(d == CityDistrict::Entertainment ? 0.9f : 0.38f, 1.0f, night);
    const size_t wantCars = static_cast<size_t>(std::clamp(52.0f * live.traffic * kBusy[static_cast<size_t>(d)] * clock, 0.0f, 130.0f));
    const size_t wantPeople = static_cast<size_t>(std::clamp(38.0f * live.pedestrians * kBusy[static_cast<size_t>(d)] * clock, 0.0f, 90.0f));

    std::erase_if(cars_, [&](const CityCar& c) {
        const V2 q = V2(c.pos) - V2(eye);
        const float l = glm::length(q);
        const bool seen = glm::dot(q, look) > 0.3f * l;
        return l > kReach + 15.0f || (!seen && l > kReach * 0.8f) || (c.waited > 45.0f && !seen && l > 40.0f) || !std::isfinite(c.s);
    });
    std::erase_if(people_, [&](const CityPerson& p) { return glm::distance(V2(p.pos), V2(eye)) > kPeopleReach + 8.0f; });
    for (int pass = 0; !warm_ && pass < 900; ++pass) { // The first time the streets are already full
        if (cars_.size() < wantCars) SpawnCar(eye, look, true);
        if (people_.size() < wantPeople) SpawnPerson(eye, look, true);
    }
    warm_ = true;
    for (int tries = 0; tries < 3; ++tries) {
        if (cars_.size() < wantCars) SpawnCar(eye, look, false);
        if (people_.size() < wantPeople) SpawnPerson(eye, look, false);
    }
    // Small steps, so it also works at few frames per second
    const int steps = std::max(1, static_cast<int>(std::ceil(dt / 0.034f)));
    for (int k = 0; k < steps; ++k) {
        const float t = dt / static_cast<float>(steps);
        for (CityCar& c : cars_) DriveCar(c, t, signalTime, live, obstacles);
        for (CityPerson& p : people_) Walk(p, t, signalTime, live, obstacles);
    }
}

} // namespace oge
