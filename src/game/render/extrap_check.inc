// Whole-step test. Only prepare touches this state. Compare before making the
// next prediction, including holds. Gaps and new identities have no target.
namespace check {
uint64_t samples = 0;
struct Sample {
    std::vector<float> errors;
    float worst = -1;
    uint64_t frame = 0;
    uint32_t moby = 0;
    int joint = -1;
    const char* cause = "";
    void add(float e, uint64_t f, uint32_t m, int j, const char* why) {
        if (!std::isfinite(e)) return;
        errors.push_back(e);
        ++samples;
        if (e > worst) {
            worst = e;
            frame = f;
            moby = m;
            joint = j;
            cause = why;
        }
    }
};
using Table = std::map<std::pair<int, std::string>, Sample>;
Table table;
struct Prediction {
    glm::mat4 world{1};
    uint32_t first, count, clip, owner;
    const char* reason;
};
std::unordered_map<uint64_t, Prediction> predicted;
std::vector<MrpMat4> joints;
glm::mat4 camera{1};
uint64_t target = 0;
bool held = false;
float distance(const glm::mat4& a, const glm::mat4& b) {
    return glm::length(glm::vec3(a[3]) / a[3].w - glm::vec3(b[3]) / b[3].w);
}
float angle(const glm::mat4& a, const glm::mat4& b) {
    // Frobenius distance between rotations = sqrt(8) sin(angle/2).
    // Subtracting the axes first avoids a floor from acos near identity.
    double sum = 0;
    for (int i = 0; i < 3; ++i) {
        const auto d = glm::normalize(glm::dvec3(a[i])) - glm::normalize(glm::dvec3(b[i]));
        sum += glm::dot(d, d);
    }
    return float(glm::degrees(2 * std::asin(std::min(std::sqrt(sum / 8), 1.0))));
}
std::map<std::pair<int, std::string>, uint64_t> coverage;
// Distances in the pictures actually drawn. Keep one step of scalars,
// including zero motion, until the matching identity is seen again.
struct Between {
    float pose, body;
    const char* reason;
};
struct Picture {
    uint64_t step;
    int thousandths;
    glm::mat4 eye;
    std::unordered_map<uint64_t, Between> objects;
};
std::vector<Picture> pictures;
struct Parts {
    std::vector<float> values;
    std::map<std::string, unsigned> reasons;
    unsigned zero = 0, one = 0;
};
std::map<std::tuple<int, int, std::string>, Parts> parts;
float travel(const MrpMat4* a, const MrpMat4* b, unsigned count) {
    double sum = 0;
    for (unsigned j = 0; j < count; ++j) {
        const auto d = joint_mat(a[j]) - joint_mat(b[j]);
        for (int c = 0; c < 4; ++c) sum += glm::length(glm::vec3(d[c]));
    }
    return float(sum / count);
}
glm::mat4 start_eye{1};
void compare_pictures(const Frame& f, uint64_t step, const glm::mat4& actual) {
    for (const auto& pic : pictures) {
        if (pic.step + 1 != step || !g_mh_prev.ok || g_mh_prev.frame != pic.step) continue;
        auto record = [&](int id, const char* what, float moved, float all, const char* why) {
            if (!(all > .0001f) || !std::isfinite(moved / all)) return;
            auto& p = parts[{id, pic.thousandths, what}];
            float r = moved / all;
            p.values.push_back(r);
            ++samples;
            ++p.reasons[why];
            static const bool detail = std::getenv("RAC1_EXTRAP_CHECK") && std::atoi(std::getenv("RAC1_EXTRAP_CHECK")) > 1;
            if (detail) std::printf("[extrap-sample] %llu %d %s %d %.6g %.6g %s\n", static_cast<unsigned long long>(pic.step),
                                    id, what, pic.thousandths, r, all, why);
            p.zero += r < .01f;
            p.one += std::abs(r - 1) < .01f;
        };
        record(-1, "camera", distance(start_eye, pic.eye), distance(start_eye, actual), "view");
        record(-1, "turn", angle(start_eye, pic.eye), angle(start_eye, actual), "view");
        for (const auto& x : f.xf) {
            const auto key = mx_key(x);
            const auto it = pic.objects.find(key);
            const auto old = g_mh_prev.w.find(key);
            if (it == pic.objects.end() || old == g_mh_prev.w.end()) continue;
            const auto& b = it->second;
            const auto& a = old->second;
            record(x.class_id, "position", b.body, distance(a.W, x.W), b.reason);
            if (a.joint_count && a.joint_count == x.joint_count)
                record(x.class_id, "pose", b.pose, travel(g_mh_prev.joints.data() + a.joint_first, f.joints_all.data() + x.joint_first, a.joint_count), b.reason);
        }
    }
    pictures.clear();
    start_eye = actual;
}
void report();
void measure(const Frame& f, uint64_t step, const glm::mat4& actual) {
    compare_pictures(f, step, actual);
    if (target != step) return;
    if (samples >= 16000000) report(); // long interactive checks: report in bounded windows
    auto& cam = table[{-1, "camera"}];
    const bool jump = distance(camera, actual) > 12 || angle(camera, actual) > 75;
    const char* why = jump ? "cut-at-target" : held ? "cut/history" : "camera-motion";
    cam.add(distance(camera, actual), step, 0, -1, why);
    table[{-1, "camera-deg"}].add(angle(camera, actual), step, 0, -1, why);
    for (const auto& x : f.xf) {
        const auto it = predicted.find(mx_key(x));
        if (it == predicted.end()) continue;
        const auto& p = it->second;
        ++coverage[{x.class_id, p.reason}];
        const float err = distance(p.world, x.W);
        const char* cause = jump ? "cut-at-target" : p.clip != x.clip() ? "clip-change" : err > 8 ? "jump" : p.reason;
        table[{x.class_id, "body"}].add(err, step, x.moby, -1, cause);
        table[{x.class_id, "body-deg"}].add(angle(p.world, x.W), step, x.moby, -1, cause);
        if (p.owner) {
            table[{x.class_id, "attachment"}].add(err, step, x.moby, -1, cause);
            table[{x.class_id, "attachment-deg"}].add(angle(p.world, x.W), step, x.moby, -1, cause);
        }
        if (p.count != x.joint_count) continue;
        for (uint32_t j = 0; j < p.count; ++j) {
            const auto a = joint_mat(joints[p.first + j]), b = joint_mat(f.joints_all[x.joint_first + j]);
            // Compare joint origins, not skin-matrix translations. Remove
            // the inverse bind and express both in the same body frame.
            glm::vec4 bind(0, 0, 0, 1);
            if (x.cg && x.cg->asset && j < x.cg->asset->inverse_bind.size()) {
                const auto& v = x.cg->asset->inverse_bind[j];
                glm::mat4 ib = glm::make_mat4(v.data());
                for (int i = 0; i < 4; ++i)
                    ib[i].w = i == 3 ? 1.f : 0.f;
                if (std::abs(glm::determinant(ib)) > 1e-12f) bind = glm::inverse(ib)[3];
            }
            const float e = glm::length(glm::vec3(x.W * ((a - b) * bind))) / std::abs(x.W[3].w);
            table[{x.class_id, "joint"}].add(e, step, x.moby, j, cause);
            table[{x.class_id, "joint-deg"}].add(angle(a, b), step, x.moby, j, cause);
        }
    }
}
void report() {
    for (auto& [key, count] : coverage)
        std::printf("[extrap-coverage] class=%d %s n=%llu\n", key.first, key.second.c_str(), static_cast<unsigned long long>(count));
    for (auto& [key, s] : table) {
        auto& v = s.errors;
        if (v.empty()) continue;
        std::sort(v.begin(), v.end());
        auto q = [&](size_t pc) { return v[(v.size() - 1) * pc / 100]; };
        std::printf("[extrap-check] class=%d %s n=%zu median=%.7g p90=%.7g p99=%.7g worst=%.7g step=%llu moby=%08x joint=%d reason=%s\n", key.first,
                    key.second.c_str(), v.size(), q(50), q(90), q(99), s.worst, static_cast<unsigned long long>(s.frame), s.moby, s.joint, s.cause);
    }
    for (auto& [key, p] : parts) {
        auto [id, fraction, what] = key;
        auto& v = p.values;
        std::sort(v.begin(), v.end());
        auto q = [&](size_t pc) { return v[(v.size() - 1) * pc / 100]; };
        std::printf("[extrap-part] class=%d %s fraction=%.3f n=%zu median=%.4f p10=%.4f p90=%.4f zero=%u one=%u", id, what.c_str(),
                    fraction / 1000., v.size(), q(50), q(10), q(90), p.zero, p.one);
        for (const auto& [why, count] : p.reasons) std::printf(" %s=%u", why.c_str(), count);
        std::printf("\n");
    }
    parts.clear();
    samples = 0;
    table.clear();
    coverage.clear();
}
} // namespace check
