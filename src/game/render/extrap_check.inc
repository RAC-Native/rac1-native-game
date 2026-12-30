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
void report();
void measure(const Frame& f, uint64_t step, const glm::mat4& actual) {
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
    samples = 0;
    table.clear();
    coverage.clear();
}
} // namespace check
