/* The vertex stage of the usual rows of strips, four vertices at a time, straight to the device's vertices: a part of
 * zr_scene.cpp, which includes it in its unnamed namespace. The steps are those of stage_skin, stage_positions and
 * stage_colors in the same order of operations, each lane one vertex, so that every bit is the same in the console's
 * float mode; those stay the reference, and take whatever four_kind and four_fits refuse. ZOHAR_VERTEX_FOURS_CHECK=1
 * computes every row both ways and reports what differs, 2 also ends the program there (for tests). */

typedef float Four __attribute__((vector_size(16)));
typedef int32_t FourInt __attribute__((vector_size(16)));
typedef uint32_t FourBits __attribute__((vector_size(16)));

inline Four four(float f) {
    return Four{f, f, f, f};
}
/* Where the mask is set a, elsewhere b. */
inline Four four_pick(FourInt mask, Four a, Four b) {
    return reinterpret_cast<Four>((mask & reinterpret_cast<FourInt>(a)) | (~mask & reinterpret_cast<FourInt>(b)));
}
inline Four four_abs(Four a) {
    return reinterpret_cast<Four>(reinterpret_cast<FourInt>(a) & 0x7FFFFFFF);
}
inline Four four_sqrt(Four a) {
#if defined(__aarch64__)
    return vsqrtq_f32(a);
#elif defined(__SSE2__)
    return _mm_sqrt_ps(a);
#else
    return Four{std::sqrt(a[0]), std::sqrt(a[1]), std::sqrt(a[2]), std::sqrt(a[3])};
#endif
}
inline bool four_any(FourInt mask) {
#if defined(__aarch64__)
    return vmaxvq_u32(reinterpret_cast<uint32x4_t>(mask)) != 0;
#elif defined(__SSE2__)
    return _mm_movemask_ps(reinterpret_cast<__m128>(mask)) != 0;
#else
    return (mask[0] | mask[1] | mask[2] | mask[3]) != 0;
#endif
}
inline Four four_load(const void *p) {
    Four v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}
/* Lanes 0 to 3 of four records of four numbers, and lanes 0 to 2 of four records of three. */
inline void four_records4(const float *p, Four out[4]) {
#if defined(__aarch64__)
    const float32x4x4_t v = vld4q_f32(p);
    for (int k = 0; k < 4; k++)
        out[k] = v.val[k];
#else
    for (int k = 0; k < 4; k++)
        out[k] = Four{p[k], p[4 + k], p[8 + k], p[12 + k]};
#endif
}
inline void four_records3(const float *p, Four out[3]) {
#if defined(__aarch64__)
    const float32x4x3_t v = vld3q_f32(p);
    for (int k = 0; k < 3; k++)
        out[k] = v.val[k];
#else
    for (int k = 0; k < 3; k++)
        out[k] = Four{p[k], p[3 + k], p[6 + k], p[9 + k]};
#endif
}
inline Four four_dot3(const Four a[3], const Four b[3]) {
    return (a[0] * b[0] + a[1] * b[1]) + a[2] * b[2];
}
/* color_byte of four lanes. */
inline FourBits four_byte(Four value, Four limit) {
    value = four_pick(value < limit, value, limit);
    value = four_pick(value < -2147483520.0f, four(-2147483520.0f), value);
    return reinterpret_cast<FourBits>(__builtin_convertvector(value, FourInt)) & 0xFFu;
}

/* Whether the positions, coordinates and fog of the input can take this way. */
bool four_fits(const StageInput &in) {
    return !in.projector && !in.screen_sample && !in.no_clip_test;
}

/* The colors this way knows. */
enum FourKind { kFourNone = -1, kFourFlat, kFourVertex, kFourLight, kFourTwoStrips, kFourTwoStripsAdd, kFourTwoStripsFront, kFourHighlight };

int four_kind(const StageInput &in, const ColorSetup &s, uint32_t count) {
    if (in.flat)
        return kFourFlat;
    const ZrLightParams &l = *s.lights;
    if (in.hard_step || in.alpha_fade || in.distance_fade[1] != 0.0f || (in.point_lights && l.point_count > 0))
        return kFourNone;
    if (!s.lit)
        return s.program == kProgramLight ? kFourVertex : kFourNone;
    if (l.program == ZR_LIGHT_PROGRAM_SIX_SPLIT || l.program == ZR_LIGHT_PROGRAM_FIELD)
        return kFourNone;
    if (in.normals)
        for (uint32_t i = 0; i < count * 3; i++)
            if (!(std::fabs(in.normals[i]) < kWideLane))
                return kFourNone;
    switch (s.program) {
    case kProgramLight: return kFourLight;
    case kProgramTwoStrips: return s.front_programs ? kFourTwoStripsFront : s.add_rigid ? kFourTwoStripsAdd : kFourTwoStrips;
    case kProgramHighlight: return s.add_rigid ? kFourNone : kFourHighlight;
    default: return kFourNone;
    }
}

/* stage_skin: the three lanes of a vertex at once. */
uint32_t four_skin(const float *positions, const float *normals, const uint8_t *indices, const float *weights, uint32_t count,
                   uint32_t joint_mode, const float *bones, uint32_t bone_count, float *positions_out, float *normals_out) {
    uint32_t bad = 0;
    const uint32_t limit = joint_mode == 1 ? 1 : joint_mode == 2 ? 2 : 4;
    for (uint32_t i = 0; i < count; i++) {
        const float *p = positions + i * 4ull, *n = normals ? normals + i * 3ull : nullptr;
        const Four px = four(p[0]), py = four(p[1]), pz = four(p[2]);
        const Four nx = four(n ? n[0] : 0.0f), ny = four(n ? n[1] : 0.0f), nz = four(n ? n[2] : 0.0f);
        const float s = p[3];
        Four sum = four(0.0f), normal = four(0.0f);
        for (uint32_t k = 0; k < limit; k++) {
            const uint32_t index = indices[i * 4ull + k];
            if (index == 0xFF) {
                if (joint_mode == 4)
                    break;
                continue;
            }
            if (index >= bone_count) {
                bad++;
                continue;
            }
            const float *m = bones + index * 16ull;
            const Four x = four_load(m), y = four_load(m + 4), z = four_load(m + 8), t = four_load(m + 12);
            const Four w = four(joint_mode == 1 ? 1.0f : weights[i * 4ull + k]);
            sum += w * (((x * px + y * py) + z * pz) + t);
            normal += w * ((x * nx + y * ny) + z * nz);
        }
        sum[3] = s;
        std::memcpy(positions_out + i * 4ull, &sum, 16);
        if (n)
            std::memcpy(normals_out + i * 3ull, &normal, 12);
    }
    return bad;
}

/* zr_frame_convert's fog and stage_positions' result in one: what a vertex of the reference is to the device. */
void four_reference(const StageInput &in, uint32_t count, uint32_t from, Zr2dVertex *strip, uint8_t *clip, uint16_t *beyond,
                    float *xyz, ZrGpuVertex *out, uint32_t *flags) {
    StageInput part = in;
    part.positions += from * 4ull;
    part.tex_t += from;
    if (part.normals)
        part.normals += from * 3ull;
    stage_positions(part, count, strip, clip, nullptr, beyond, xyz, false);
    for (uint32_t i = 0; i < count; i++) {
        zr_frame_convert(&strip[i], &out[i]);
        std::memcpy(&out[i].x, xyz + i * 3ull, 12);
        flags[i] = clip[i] | static_cast<uint32_t>(beyond[i]) << 1;
    }
}

/* stage_positions of count vertices, at least four. flags: bit 0 the clip, the bits of beyond above it. The colors stay
 * for four_colors. */
void four_positions(const StageInput &in, uint32_t count, ZrGpuVertex *out, uint32_t *flags) {
    /* zr_frame_convert's quotient, in the console's float mode: the divisor is hidden from the compiler, which would work
     * the table out beforehand and round it to the nearest. */
    static const std::array<float, 256> kFog = [] {
        static volatile float whole = 255.0f;
        std::array<float, 256> table;
        for (int i = 0; i < 256; i++)
            table[static_cast<size_t>(i)] = static_cast<float>(static_cast<uint8_t>(i)) / whole;
        return table;
    }();
    const ZrViewParams &view = *in.view;
    Four m[16], scale[3], offset[3];
    for (int i = 0; i < 16; i++)
        m[i] = four(in.clip_matrix[i]);
    for (int i = 0; i < 3; i++) {
        scale[i] = four(view.screen_scale[i]);
        offset[i] = four(view.screen_offset[i]);
    }
    if (in.depth_offset != 0.0f)
        offset[2] = four(view.screen_offset[2] + in.depth_offset);
    const int32_t ox = static_cast<int32_t>(view.draw_origin[0] * 16.0f), oy = static_cast<int32_t>(view.draw_origin[1] * 16.0f);
    const FourInt origin_x = {ox, ox, ox, ox}, origin_y = {oy, oy, oy, oy};
    const Four scroll_s = four(in.uv_scroll[0]), scroll_t = four(in.uv_scroll[1]);
    const Four us = four(in.u_scale), uo = four(in.u_offset), vs = four(in.v_scale), vo = four(in.v_offset);
    const Four fog_low = four(in.fog_params[0]), fog_high = four(in.fog_params[1]), fog_add = four(in.fog_params[2]),
               fog_q = four(in.fog_params[3]);
    const bool fog_one = in.fog_off || in.fog_constant;
    const Four fog_all = four(kFog[in.fog_off ? 255 : clamp_byte(in.fog_value)]);
    const Four zero = four(0.0f), far_out = four(16777216.0f);
    for (uint32_t at = 0; at < count; at += 4) {
        if (at + 4 > count)
            at = count - 4; /* the last four again, with the same results */
        Four p[4];
        four_records4(in.positions + at * 4ull, p);
        const Four x = ((m[0] * p[0] + m[4] * p[1]) + m[8] * p[2]) + m[12];
        const Four y = ((m[1] * p[0] + m[5] * p[1]) + m[9] * p[2]) + m[13];
        const Four z = ((m[2] * p[0] + m[6] * p[1]) + m[10] * p[2]) + m[14];
        const Four w = ((m[3] * p[0] + m[7] * p[1]) + m[11] * p[2]) + m[15];
        const Four limit = four_abs(w), side = limit * kClipGuard, ax = four_abs(x), ay = four_abs(y), az = four_abs(z);
        const FourInt nonzero = limit > zero;
        const FourInt inside = (ax <= side) & (ay <= side) & nonzero & ((az <= limit) | (w < zero) | (z < -limit));
        if (four_any(~inside & (limit <= kDirectClipW))) {
            /* A vertex in the plane of the camera takes a way of its own (kDirectClipW). */
            Zr2dVertex strip[4];
            uint8_t clip[4];
            uint16_t beyond[4];
            float xyz[12];
            four_reference(in, 4, at, strip, clip, beyond, xyz, out + at, flags + at);
            continue;
        }
        const FourInt before = w > zero;
        FourInt f = ~((ax <= limit) & (ay <= limit) & (az <= limit) & nonzero) & 1;
        f |= ((w <= zero) & 0x10) | ((x < -4.0f * w) & 0x20) | ((x > 4.0f * w) & 0x40) | ((y < zero - w) & 0x80) | ((y > w) & 0x100);
        f |= (before & (ay <= limit) & (az <= limit) & 2) | ((x < zero) & 4) | ((x > zero) & 8);
        f = ((f << 1) & inside) | (~inside & 1);
        std::memcpy(flags + at, &f, 16);
        const Four q = four(1.0f) / w;
        Four sx = x * q * scale[0] + offset[0], sy = y * q * scale[1] + offset[1];
        const Four sz = z * q * scale[2] + offset[2];
        sx = four_pick(sx > -far_out, sx, -far_out);
        sx = four_pick(sx > far_out, far_out, sx);
        sy = four_pick(sy > -far_out, sy, -far_out);
        sy = four_pick(sy > far_out, far_out, sy);
        const Four X = __builtin_convertvector(__builtin_convertvector(sx * 16.0f, FourInt) - origin_x, Four) * 0.0625f;
        const Four Y = __builtin_convertvector(__builtin_convertvector(sy * 16.0f, FourInt) - origin_y, Four) * 0.0625f;
        const FourInt whole = before & (sz >= zero) & (sz < 16777215.0f);
        const Four Z = four_pick(
            whole, __builtin_convertvector(__builtin_convertvector(four_pick(whole, sz, zero), FourInt), Four), sz);
        const Four u = (p[3] + scroll_s) * us + uo, v = (four_load(in.tex_t + at) + scroll_t) * vs + vo;
        Four fog = fog_all;
        if (!fog_one) {
            Four value = fog_add + fog_q * q;
            value = four_pick(value < fog_low, fog_low, value);
            value = four_pick(value > fog_high, fog_high, value);
            value = four_pick(before, value, fog_high);
            value = four_pick(value > zero, value, zero);
            value = four_pick(value >= 255.0f, four(255.0f), value);
            const FourInt level = __builtin_convertvector(value, FourInt);
            fog = Four{kFog[static_cast<uint8_t>(level[0])], kFog[static_cast<uint8_t>(level[1])],
                       kFog[static_cast<uint8_t>(level[2])], kFog[static_cast<uint8_t>(level[3])]};
        }
        auto kept = [&inside](Four a) { return reinterpret_cast<Four>(reinterpret_cast<FourInt>(a) & inside); };
        /* Lanes to records of eight numbers: x y z q, u v color fog. */
        const Four a[4] = {kept(X), kept(Y), kept(Z), kept(q)}, b[4] = {kept(u), kept(v), zero, kept(fog)};
        auto turned = [](const Four l[4], Four r[4]) {
            const Four xy0 = __builtin_shufflevector(l[0], l[1], 0, 4, 1, 5), xy1 = __builtin_shufflevector(l[0], l[1], 2, 6, 3, 7);
            const Four zw0 = __builtin_shufflevector(l[2], l[3], 0, 4, 1, 5), zw1 = __builtin_shufflevector(l[2], l[3], 2, 6, 3, 7);
            r[0] = __builtin_shufflevector(xy0, zw0, 0, 1, 4, 5);
            r[1] = __builtin_shufflevector(xy0, zw0, 2, 3, 6, 7);
            r[2] = __builtin_shufflevector(xy1, zw1, 0, 1, 4, 5);
            r[3] = __builtin_shufflevector(xy1, zw1, 2, 3, 6, 7);
        };
        Four first[4], last[4];
        turned(a, first);
        turned(b, last);
        for (int k = 0; k < 4; k++) {
            std::memcpy(&out[at + static_cast<uint32_t>(k)].x, &first[k], 16);
            std::memcpy(&out[at + static_cast<uint32_t>(k)].u, &last[k], 16);
        }
    }
}

/* stage_colors of count vertices, at least four, for a kind of four_kind: into the device's vertices, and the color of the
 * highlight strip into highlight where the kind has one. A vertex outside the clip volume gets 0, as there. */
template <int KIND>
void four_colors(const StageInput &in, const ColorSetup &s, uint32_t count, const uint32_t *flags, ZrGpuVertex *out,
                 uint32_t *highlight) {
    constexpr bool kLit = KIND >= kFourLight, kStrips = KIND == kFourTwoStrips || KIND == kFourTwoStripsAdd || KIND == kFourTwoStripsFront;
    const ZrLightParams &l = *s.lights;
    const Four zero = four(0.0f), full = four(255.0f), alpha_limit = four(in.alpha_limit);
    Four multiply[4], material[4], ambient[3], direction[3][3], color[3][3], camera[3], specular[3], specular_color[3];
    for (int k = 0; k < 4; k++) {
        multiply[k] = four(in.multiply_color[k]);
        material[k] = four(in.material_color[k]);
    }
    for (int k = 0; k < 3; k++) {
        ambient[k] = four(l.ambient[k]);
        camera[k] = four(l.camera[k]);
        specular[k] = four(in.specular[k]);
        specular_color[k] = four(in.specular_color[k]);
        for (int i = 0; i < 3; i++) {
            direction[i][k] = four(l.direction[i][k]);
            color[i][k] = four(l.color[i][k]);
        }
    }
    for (uint32_t at = 0; at < count; at += 4) {
        if (at + 4 > count)
            at = count - 4;
        FourInt f;
        std::memcpy(&f, flags + at, 16);
        const FourBits kept = reinterpret_cast<FourBits>((f & 1) == 0);
        FourBits rgba = {0, 0, 0, 0}, second = {0, 0, 0, 0};
        if (KIND == kFourFlat) {
            rgba = FourBits{in.flat_color, in.flat_color, in.flat_color, in.flat_color};
        } else {
            Four c[4];
            if (in.float_colors) {
                four_records4(in.float_colors + at * 4ull, c);
            } else if (in.byte_colors) {
                FourInt bytes;
                std::memcpy(&bytes, in.byte_colors + at * 4ull, 16);
                for (int k = 0; k < 4; k++)
                    c[k] = __builtin_convertvector(in.byte_colors_signed ? (bytes << (24 - 8 * k)) >> 24 : (bytes >> (8 * k)) & 0xFF,
                                                   Four);
            } else {
                c[0] = c[1] = c[2] = c[3] = four(128.0f);
            }
            if (!kLit) {
                for (int k = 0; k < 4; k++)
                    rgba |= four_byte(c[k] * multiply[k] + zero, full) << (8 * k);
            } else {
                Four n[3] = {zero, zero, zero}, weight[3];
                if (in.normals)
                    four_records3(in.normals + at * 3ull, n);
                for (int k = 0; k < 3; k++) {
                    const Four d = four_dot3(n, direction[k]);
                    weight[k] = in.normals ? four_pick(d > zero, d, zero) : zero;
                }
                Four lit[3];
                for (int k = 0; k < 3; k++) {
                    const Four sum = (weight[0] * color[0][k] + weight[1] * color[1][k]) + weight[2] * color[2][k];
                    lit[k] = (sum * material[k] + ambient[k]) * c[k];
                }
                Four shine[3];
                if (KIND != kFourLight) {
                    /* The camera's direction mirrored at the normal, and the lights in it. */
                    Four p[4], t[3], mirrored[3], power[3];
                    four_records4(in.positions + at * 4ull, p);
                    for (int k = 0; k < 3; k++)
                        t[k] = camera[k] - p[k];
                    const Four square = four_dot3(t, t);
                    const Four r = four_pick(square > zero, four(1.0f) / four_sqrt(square), zero);
                    const Four along = four_dot3(n, t);
                    for (int k = 0; k < 3; k++) {
                        const Four a = n[k] * along;
                        mirrored[k] = (a * r + a * r) - t[k] * r;
                    }
                    for (int k = 0; k < 3; k++) {
                        Four q = four_dot3(mirrored, direction[k]);
                        q = four_pick(q > zero, q, zero);
                        for (int step = 0; step < in.squarings; step++)
                            q = q * q;
                        power[k] = q;
                    }
                    for (int k = 0; k < 3; k++)
                        shine[k] = (power[0] * color[0][k] + power[1] * color[1][k]) + power[2] * color[2][k];
                }
                for (int k = 0; k < 3; k++) {
                    Four value = zero + lit[k];
                    if (KIND == kFourHighlight)
                        value = four_pick(lit[k] < full, lit[k], full) + shine[k] * specular[k] * c[k];
                    rgba |= four_byte(value, full) << (8 * k);
                    if (kStrips) {
                        const Four over = KIND == kFourTwoStripsFront ? shine[k] * specular_color[k] * 128.0f
                                          : KIND == kFourTwoStripsAdd ? (shine[k] * specular[k]) * c[k]
                                                                      : shine[k] * (c[k] * specular[k]);
                        second |= four_byte(over, full) << (8 * k);
                    }
                }
                rgba |= four_byte(material[3] * c[3], alpha_limit) << 24;
                if (kStrips)
                    second |= (KIND == kFourTwoStripsFront ? FourBits{128, 128, 128, 128} : four_byte(c[3], four(128.0f))) << 24;
            }
        }
        rgba &= kept;
        for (uint32_t k = 0; k < 4; k++)
            std::memcpy(&out[at + k].r, reinterpret_cast<const uint8_t *>(&rgba) + k * 4, 4);
        if (kStrips && highlight) {
            second &= kept;
            std::memcpy(highlight + at, &second, 16);
        }
    }
}

void four_colors(int kind, const StageInput &in, const ColorSetup &s, uint32_t count, const uint32_t *flags, ZrGpuVertex *out,
                 uint32_t *highlight) {
    switch (kind) {
    case kFourFlat: four_colors<kFourFlat>(in, s, count, flags, out, highlight); break;
    case kFourVertex: four_colors<kFourVertex>(in, s, count, flags, out, highlight); break;
    case kFourLight: four_colors<kFourLight>(in, s, count, flags, out, highlight); break;
    case kFourTwoStrips: four_colors<kFourTwoStrips>(in, s, count, flags, out, highlight); break;
    case kFourTwoStripsAdd: four_colors<kFourTwoStripsAdd>(in, s, count, flags, out, highlight); break;
    case kFourTwoStripsFront: four_colors<kFourTwoStripsFront>(in, s, count, flags, out, highlight); break;
    default: four_colors<kFourHighlight>(in, s, count, flags, out, highlight); break;
    }
}

/* stage_assemble on the flags of four_positions: writes to out, which has room for 3 (count - 2), and returns the end. */
uint32_t *four_assemble(const uint32_t *flags, const uint8_t *skip, uint32_t count, uint32_t from, uint32_t *out,
                        uint32_t &rejected, uint32_t &culled) {
    constexpr uint32_t kOut = static_cast<uint32_t>(kFrustumOutMask) << 1;
    uint32_t gone = 0, away = 0;
    for (uint32_t i = 2; i < count; i++) {
        const uint32_t a = flags[i - 2], b = flags[i - 1], c = flags[i];
        const bool out_of_view = ((a | b | c) & 1u) != 0 || ((a & b & c) & kOut) != 0;
        const bool turned = !out_of_view && skip && skip[i];
        out[0] = from + i - 2;
        out[1] = from + i - 1;
        out[2] = from + i;
        out += out_of_view || turned ? 0 : 3;
        gone += out_of_view;
        away += turned;
    }
    rejected += gone;
    culled += away;
    return out;
}

int four_checks() {
    static const int wanted = [] {
        const char *value = std::getenv("ZOHAR_VERTEX_FOURS_CHECK");
        return value && value[0] >= '1' && value[0] <= '2' ? value[0] - '0' : 0;
    }();
    return wanted;
}

/* The check of the joints' sums, before they are written: they may be made in place. */
void four_check_skin(const float *positions, const float *normals, const uint8_t *indices, const float *weights, uint32_t count,
                     uint32_t joint_mode, const float *bones, uint32_t bone_count) {
    static uint64_t checked = 0, wrong = 0, told = 0;
    std::vector<float> a(count * 7ull), b(count * 7ull);
    const uint32_t bad_a = four_skin(positions, normals, indices, weights, count, joint_mode, bones, bone_count, a.data(),
                                     a.data() + count * 4ull);
    const uint32_t bad_b = stage_skin(positions, normals, indices, weights, count, joint_mode, bones, bone_count, b.data(),
                                      b.data() + count * 4ull);
    for (uint32_t i = 0; i < count; i++)
        wrong += std::memcmp(&a[i * 4ull], &b[i * 4ull], 16) != 0 ||
                 std::memcmp(&a[(count * 4ull) + i * 3ull], &b[(count * 4ull) + i * 3ull], 12) != 0;
    wrong += bad_a != bad_b;
    if (wrong && four_checks() == 2)
        std::abort();
    checked += count;
    if (checked >= told + 1000000) {
        told = checked;
        zlog_write(log_channel(), wrong ? ZLOG_ERROR : ZLOG_INFO, "vertex fours: %llu vertices with joints checked, %llu differ",
                   static_cast<unsigned long long>(checked), static_cast<unsigned long long>(wrong));
    }
}

/* The check of a row: the reference again, and what differs from it. by_one is the reference (draw_row). */
template <typename Reference>
void four_check(uint32_t count, int kind, const ZrGpuVertex *device, const uint32_t *flags, const uint32_t *highlight,
                const Reference &by_one, std::vector<ZrGpuVertex> &vertices, std::vector<uint32_t> &words) {
    static uint64_t checked = 0, wrong = 0, told = 0;
    vertices.resize(count);
    words.resize(count * 2ull);
    by_one(vertices.data(), words.data(), highlight ? words.data() + count : nullptr);
    for (uint32_t i = 0; i < count; i++) {
        const bool same = std::memcmp(&device[i], &vertices[i], sizeof(ZrGpuVertex)) == 0 && flags[i] == words[i] &&
                          (!highlight || highlight[i] == words[count + i]);
        if (!same && wrong++ < 12) {
            uint32_t a[8], b[8];
            std::memcpy(a, &device[i], 32);
            std::memcpy(b, &vertices[i], 32);
            zlog_write(log_channel(), ZLOG_ERROR,
                       "vertex fours: kind %d vertex %u of %u differs: %08x %08x %08x %08x %08x %08x %08x %08x flags %x, the reference "
                       "%08x %08x %08x %08x %08x %08x %08x %08x flags %x, second %08x %08x",
                       kind, i, count, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], flags[i], b[0], b[1], b[2], b[3], b[4], b[5],
                       b[6], b[7], words[i], highlight ? highlight[i] : 0u, highlight ? words[count + i] : 0u);
        }
    }
    if (wrong && four_checks() == 2)
        std::abort();
    checked += count;
    if (checked >= told + 1000000) {
        told = checked;
        zlog_write(log_channel(), ZLOG_INFO, "vertex fours: %llu vertices checked, %llu differ",
                   static_cast<unsigned long long>(checked), static_cast<unsigned long long>(wrong));
    }
}
