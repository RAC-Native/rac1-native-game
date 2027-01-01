// Hero slots are placed from the nine chain matrices at PLAYER+0xac0
// (0x20f580 in ovl_20.cpp). Resolve their last joint just as JointMask::select
// does, without touching the scratchpad. Never keep EE pointers to follow.
int chain_tip(uint32_t owner, uint32_t id) {
    auto valid = [](uint32_t a, uint32_t n) { return a && a < ee_ram_size() && n <= ee_ram_size() - a; };
    if (!valid(owner, 256) || id >= 256) return -1;
    const auto cls = lwu(owner + 0x24);
    if (!valid(cls, 32)) return -1;
    const auto table = lwu(cls + 0x1c);
    if (!valid(table, 8 + 4 * id)) return -1;
    const auto chain = lwu(table + 4 + 4 * id);
    if (!valid(chain, 4)) return -1;
    const auto n = lhu(chain);
    return n && n <= 128 && valid(chain, 4 + n) ? int(lbu(chain + 3 + n)) : -1;
}
void equipped(Frame::MobyXf& x) {
    const uint32_t hero = hero_view().moby;
    if (x.moby == hero) {
        x.owner = hero_view().ridden_moby;
        return;
    }
    if (x.moby == hero_view().rider_moby) x.owner = hero;
    for (int i = 0; i < 7; ++i) {
        const auto& slot = hero_view().slots[i];
        const bool second = (i == 1 || i == 3 || i == 4) && slot.moby_2 == x.moby;
        if (slot.moby != x.moby && !second) continue;
        if (slot.byte_3a != 0) return;
        x.owner = hero;
        const uint32_t item = slot.item;
        if (item >= 256) return;
        const auto index = i == 1 && second ? 3u : lwu(OV(0x00179ac0) + item * 0x4c + 12);
        if (index < 9) x.tip = chain_tip(hero, lwu(OV(0x001e7c10) + 4 * index));
        return;
    }
}

using Motion = std::unordered_map<uint32_t, glm::dmat4>;
glm::dmat4 joint_world(const Frame::MobyXf& x, const std::vector<MrpMat4>& joints, uint32_t j) {
    return glm::dmat4(x.W) * glm::dmat4(joint_mat(joints[x.joint_first + j]));
}
glm::dvec3 origin(const glm::dmat4& m) {
    return glm::dvec3(m[3]) / m[3].w;
}

// Other carried objects: require a moving child with a fixed offset in
// one moving joint's space. A stationary neighbourhood proves nothing.
// A skinning matrix includes the inverse bind, which cancels in the delta.
void find_links(Frame& f) {
    if (!g_mh_prev.ok || g_mh_cur.frame != g_mh_prev.frame + 1) return;
    for (auto& x : f.xf) {
        auto prev = g_mh_prev.w.find(mx_key(x));
        if (prev == g_mh_prev.w.end() || x.tip >= 0) continue;
        const auto point = origin(x.W);
        const auto old = origin(prev->second.W);
        const auto travel = glm::length(point - old);
        if (!(travel > 0.004 && travel < 3)) continue;
        double best = std::min(travel * 0.1, 0.002);
        for (const auto& y : f.xf) {
            if (y.moby == x.moby || y.owner == x.moby || y.joint_count < 2 || (x.known && y.moby != x.owner)) continue;
            if (glm::length(origin(y.W) - point) > 4) continue;
            auto last = g_mh_prev.w.find(mx_key(y));
            if (last == g_mh_prev.w.end() || y.joint_count != last->second.joint_count) continue;
            const auto body = glm::dmat4(last->second.W);
            if (!(std::abs(glm::determinant(body)) > 1e-18)) continue;
            if (glm::length(origin(glm::dmat4(y.W) * glm::inverse(body) * glm::dmat4(prev->second.W)) - point) < .003) continue;
            for (uint32_t j = 0; j < y.joint_count; ++j) {
                const auto before = joint_world(last->second, g_mh_prev.joints, j);
                if (!(std::abs(glm::determinant(before)) > 1e-18)) continue;
                const auto now = joint_world(y, g_mh_cur.joints, j);
                const auto expected = now * glm::inverse(before) * glm::dmat4(prev->second.W);
                const double err = glm::length(origin(expected) - point);
                if (!(err < best)) continue;
                double rotation = 0;
                for (int k = 0; k < 3; ++k)
                    rotation += glm::length(glm::normalize(glm::dvec3(expected[k])) - glm::normalize(glm::dvec3(x.W[k])));
                if (!(rotation < .003)) continue;
                best = err;
                x.owner = y.moby;
                x.tip = static_cast<int>(j);
            }
        }
        // Confirm an inferred relationship twice before using it.
        if (!x.known && (x.owner != prev->second.owner || x.tip != prev->second.tip)) x.pending = true;
    }
}

void follow_links(const Frame& f, Motion& delta, const std::vector<MrpMat4>& posed) {
    // Resolve the owner's motion first, independent of draw order. A cycle,
    // a missing owner or a new identity anywhere in the chain holds it.
    std::unordered_map<uint32_t, bool> done;
    auto resolve = [&](auto&& self, const Frame::MobyXf& child, unsigned depth) -> bool {
        if (!delta.count(child.moby) || depth > 8) return false;
        if (!child.owner || child.pending) return true;
        if (auto i = done.find(child.moby); i != done.end()) return i->second;
        done[child.moby] = false;
        const auto owner = g_mh_cur.by_address.find(child.owner);
        if (owner == g_mh_cur.by_address.end()) return false;
        const auto& x = f.xf[owner->second];
        if (!self(self, x, depth + 1)) return false;
        auto change = delta.at(child.owner);
        if (uint32_t(child.tip) < x.joint_count) {
            const auto old = joint_world(x, g_mh_cur.joints, child.tip);
            if (std::abs(glm::determinant(old)) > 1e-18) {
                const auto moved = change * joint_world(x, posed, child.tip) * glm::inverse(old);
                const auto d = glm::length(origin(moved * glm::dmat4(child.W)) - origin(change * glm::dmat4(child.W)));
                if (d < 1.5) change = moved;
            }
        }
        delta.at(child.moby) = change;
        done[child.moby] = true;
        return true;
    };
    for (const auto& child : f.xf)
        if (child.owner && !resolve(resolve, child, 0)) delta.erase(child.moby);
}
