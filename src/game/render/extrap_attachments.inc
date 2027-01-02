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
    if (x.id == hero) {
        x.owner = hero_view().ridden_moby;
        return;
    }
    if (x.id == hero_view().rider_moby) x.owner = hero;
    for (int i = 0; i < 7; ++i) {
        const auto& slot = hero_view().slots[i];
        const bool second = (i == 1 || i == 3 || i == 4) && slot.moby_2 == x.id;
        if (slot.moby != x.id && !second) continue;
        if (slot.byte_3a != 0) return;
        x.owner = hero;
        const uint32_t item = slot.item;
        if (item >= 256) return;
        const auto index = i == 1 && second ? 3u : lwu(OV(0x00179ac0) + item * 0x4c + 12);
        if (index < 9) x.tip = chain_tip(hero, lwu(OV(0x001e7c10) + 4 * index));
        return;
    }
}
