// (v1.4.0, ahead.h) The helper's walk through a submission's command buffers. Included once, in vk_replay.cpp after payload() and its kin, before replay().
//
// Its own copy of the state gets what replay() gives the real one, of the ops a program and a pipeline hang on; the rest only pass by (tests/test_draw_ahead.py sets the two against
// each other, op by op). It makes nothing, asks the game's memory nothing, and calls no Vulkan.

/// One op of the state, as replay() has it
void ahead_state(NvnState& s, uint32_t op, const uint8_t* a, uint32_t avail) {
    switch (op) {
    case NOP_SET_RT: s.rt = payload<nvn_p_set_rt>(a, avail), s.rt_serial++; break;
    case NOP_BIND_PROGRAM: {
        const auto b = payload<nvn_p_bind_program>(a, avail);
        if (b.prog) s.prog = *b.prog;
        s.has_prog = b.prog != nullptr && b.prog->nstage > 0;
        break;
    }
    case NOP_BIND_STATE: {
        const auto b = payload<nvn_p_bind_state>(a, avail);
        switch (b.kind) {
        case 0: {
            nvn_blend_st st;
            std::memcpy(&st, b.bytes, sizeof st), s.blend[st.target & 7] = st;
            break;
        }
        case 1: std::memcpy(&s.color, b.bytes, sizeof s.color); break;
        case 2: std::memcpy(&s.chmask, b.bytes, sizeof s.chmask); break;
        case 3: std::memcpy(&s.ms, b.bytes, sizeof s.ms); break;
        case 4: std::memcpy(&s.poly, b.bytes, sizeof s.poly); break;
        default: break;   // (depth and stencil: no program's or pipeline's)
        }
        break;
    }
    case NOP_BIND_VATTR: {
        const auto v = payload<nvn_p_bind_vattr>(a, avail);
        std::memset(s.vattr, 0, sizeof s.vattr);
        for (int i = 0; i < v.n && i < 16; i++) s.vattr[i] = v.st[i];
        s.nvattr = std::min(v.n, 16);
        break;
    }
    case NOP_BIND_VSTREAM: {
        const auto v = payload<nvn_p_bind_vstream>(a, avail);
        for (int i = 0; i < v.n && i < 16; i++) s.vstream[i] = v.st[i];
        break;
    }
    case NOP_BIND_TEX: case NOP_BIND_SAMP: case NOP_BIND_IMG: {
        nvn_p_bind_handles b;
        payload_handles(b, a, avail);
        if (b.stage < 0 || b.stage >= kNvnStages || b.first < 0) break;
        uint64_t* to = op == NOP_BIND_TEX ? s.tex[b.stage] : op == NOP_BIND_SAMP ? s.samp[b.stage] : s.img[b.stage];
        const int lim = op == NOP_BIND_IMG ? 32 : 128;
        int n = 0;
        while (n < b.n && b.first + n < lim) n++;
        if (!handles_unchanged(to + b.first, b.h, n)) s.tex_gen[b.stage] = ++s.bind_gen;
        for (int k = 0; k < n; k++) to[b.first + k] = b.h[k];
        break;
    }
    case NOP_DEPTH_CLAMP: s.depth_clamp = payload<nvn_p_flag>(a, avail).value != 0; break;
    case NOP_RASTER_DISCARD: s.raster_discard = payload<nvn_p_flag>(a, avail).value != 0; break;
    default: break;
    }
}

/// The game's memory a draw's uniform block is copied from, asked for ahead of the copy: a hint, which cannot fault. A block's first 512 bytes: what most programs read of theirs
struct AheadWarm {
    static constexpr uint64_t kMost = 512;
    const uint8_t* base = nullptr;
    uint64_t end = 0;
    int64_t lines = 0;
    void block(uint64_t addr, uint64_t size) {
        if (!addr || !size || addr >= end || size > end - addr) return;   // (elsewhere: not where its address says)
        const uint64_t from = addr & ~63ull, to = addr + std::min(size, kMost);
        for (uint64_t at = from; at < to; at += 64) __builtin_prefetch(base + at), lines++;
    }
};

struct AheadJob {
    const uint64_t* handles = nullptr;
    int n = 0, cb = 0;
    const uint8_t* p = nullptr;   // (where in the first of them; null: at its start)
};
/// The job's command buffers, from where the render thread begins, as it goes through them (submit_job's loop, replay())
template <class Desk, class Prepare>
void ahead_walk(const AheadJob& job, NvnState& s, Desk& desk, AheadWarm& warm, Prepare&& prepare) {
    uint32_t n = 0;
    const uint8_t* p = job.p;
    for (int cb = job.cb; cb < job.n; cb++, p = nullptr) {
        if (!job.handles[cb]) continue;
        if (!p) p = reinterpret_cast<const uint8_t*>(job.handles[cb]);
        for (;;) {
            __builtin_prefetch(p + 640);
            nvn_op_hdr h;
            std::memcpy(&h, p, sizeof h);
            if (h.op == NOP_END) break;
            const uint8_t* const a = p + 8;
            const uint32_t avail = h.size - 8;
            if (h.op == NOP_DRAW || h.op == NOP_DRAW_IDX) {
                switch (desk.place(++n)) {
                case Desk::kOff: return;
                case Desk::kLate: prepare(s, -1, n, p); break;
                case Desk::kReady:
                    if (s.has_prog && !s.raster_discard) prepare(s, h.op == NOP_DRAW ? payload<nvn_p_draw>(a, avail).prim : payload<nvn_p_draw_idx>(a, avail).prim, n, p);
                    break;
                }
            } else if (h.op == NOP_BIND_UBO) {
                const auto b = payload<nvn_p_bind_buf>(a, avail);
                warm.block(b.addr, b.size);
            } else if (h.op == NOP_BIND_BUFS) {
                nvn_p_bind_bufs b;
                payload_bufs(b, a, avail);
                if (!b.ssbo) for (int i = 0; i < b.n; i++) warm.block(b.r[i].address, b.r[i].size);
            } else {
                ahead_state(s, h.op, a, avail);
            }
            p += h.size;
        }
    }
}
