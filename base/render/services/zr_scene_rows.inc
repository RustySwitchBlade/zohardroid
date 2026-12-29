/* The rows of strips that the vertex stage on the processor computes, as jobs (included by zr_scene.cpp). draw_item
 * queues a row with everything its computation reads, helper threads and the frame's own thread compute the rows, and the
 * frame's thread draws them in the order in which they were queued, with the calls it always made. So the frame's
 * commands, vertices and indices are the same bytes with and without helpers.
 *
 * What an item points to lives only while zr_scene_draw runs, so a job copies it. The arrays of the model and the
 * prepared runs live longer: zr_model_close and prepared_item settle first. Everything else that adds to the frame or
 * changes its state settles first too (zr_frame_settle): it draws every row that waits. */

/* What the rows of one item share, copied from the item. */
struct RowShared {
    std::vector<float> bones;
    float rotation[12], projector[16], alpha_fade[7], plane_drop[8], facing_drop[8];
};

struct RowPart {
    uint32_t from, count; /* its vertices */
};

/* Whether all vertices of a strip lie beside the picture on one side of it. The test of the triangles measures the sides
 * at four times the picture's half (kFrustumOutMask), for the widest screens. */
bool strip_outside(const ZrGpuVertex *v, uint32_t count, float right, float bottom) {
    constexpr float kMargin = 2.0f; /* more than the pixel by which a picture that is smoothed over time moves */
    const auto sides = [&](const ZrGpuVertex &at) {
        return at.q > 0.0f ? (at.x < -kMargin ? 1 : 0) | (at.x > right + kMargin ? 2 : 0) | (at.y < -kMargin ? 4 : 0) |
                                 (at.y > bottom + kMargin ? 8 : 0)
                           : 0;
    };
    int all = sides(v[0]);
    for (uint32_t i = 1; all && i < count; i++)
        all &= sides(v[i]);
    return all != 0;
}

struct RowJob : RowResult {
    /* What the computation reads. */
    StageInput in;
    RunPrepare prepare;
    const PreparedRun *run = nullptr;
    const RunStep *steps = nullptr; /* of its strips */
    uint32_t strips = 0, count = 0, sides = 0;
    bool two_strips = false, unsnapped = false;
    bool drops = false;         /* strips that lie beside the picture are left out */
    float right = 0, bottom = 0; /* the picture's size in the drawing space, whose left upper corner is 0, 0 */
    const float *morph = nullptr; /* the block's shape targets, or null */
    uint32_t morph_quadwords = 0;
    /* What drawing it reads. */
    int family = 0;
    int32_t record = -1;
    bool surface_outputs = false;
    bool with_bases = false; /* the extra outputs read the color before light: computed too, and drawn with */
    ZrGpuTextureLevels levels = {};
    const Block *block = nullptr;
    const ZrModel *model = nullptr;
    int bone_count = 0;
    /* What the computation gives, beside the RowResult. */
    std::vector<RowPart> parts; /* the drawn strips */
    std::atomic<bool> done{false};
    /* What the pictures before gave for the same inputs: drawn in place of a computation, or compared with one
     * (kept_check_on). keep: where the result goes for the pictures after this one, or null. */
    const RowResult *kept = nullptr, *expected = nullptr;
    std::unique_ptr<RowResult> *keep = nullptr;
};

/* four_colors for the strips that are drawn: for those that lie one after another at once. */
void row_colors(int kind, const StageInput &in, const ColorSetup &program, uint32_t count, const uint32_t *flags,
                ZrGpuVertex *device, uint32_t *highlight, const std::vector<RowPart> &parts, uint32_t held) {
    if (held == count) {
        four_colors(kind, in, program, count, flags, device, highlight);
        return;
    }
    StageInput part = in;
    for (size_t k = 0; k < parts.size();) {
        uint32_t from = parts[k].from, end = from + parts[k].count;
        for (k++; k < parts.size() && parts[k].from == end; k++)
            end += parts[k].count;
        /* Four at least, with a vertex of a neighbour. */
        if (end - from < 4) {
            if (from > 0)
                from--;
            else
                end++;
        }
        const auto moved = [from](const auto *array, uint32_t each) { return array ? array + from * static_cast<size_t>(each) : nullptr; };
        part.positions = moved(in.positions, 4);
        part.normals = moved(in.normals, 3);
        part.float_colors = moved(in.float_colors, 4);
        part.byte_colors = moved(in.byte_colors, 4);
        four_colors(kind, part, program, end - from, flags + from, device + from, highlight ? highlight + from : nullptr);
    }
}

/* The vertex stage of a row: from its arrays to device vertices and the triangles that are kept. Reads the job alone and
 * writes its results and the thread's work arrays. In the console's float mode. */
void compute_row(StageWork &work, RowJob &job) {
    static const bool fours_on = zr_phone_way("ZOHAR_VERTEX_FOURS");
    StageInput &in = job.in;
    const PreparedRun &pr = *job.run;
    const uint32_t count = job.count, strips = job.strips, sides = job.sides;
    const bool two_strips = job.two_strips, own_second = pr.reflect || pr.six_second, second_strip = two_strips || own_second;
    RunPrepare prepare = job.prepare;
    const auto targets_of = [&](const RunStep &s) {
        return job.morph + static_cast<uint64_t>(s.local) * job.morph_quadwords * 4ull;
    };
    /* The targets of the shape blend lie strip by strip, the positions of a strip before its normals, and a value
     * past the end of its strip is 0: each strip is blended by itself, into one row. */
    if (prepare.blend_colors) {
        work.colors.resize(count * 4ull);
        for (uint32_t k = 0, from = 0; k < strips; k++) {
            const RunStep &s = job.steps[k];
            float *colors = work.colors.data() + from * 4ull;
            for (uint32_t i = 0; i < s.n; i++)
                vertex_color(in, from + i, colors + i * 4ull);
            stage_shape_blend(targets_of(s), s.n, prepare.shape_weight, prepare.shape_lanes, colors);
            from += s.n;
        }
        in.float_colors = work.colors.data();
    } else if (prepare.blend_shape) {
        work.row_positions.resize(count * 4ull);
        work.tex_t.resize(count);
        work.normals.resize(count * 3ull);
        for (uint32_t k = 0, from = 0; k < strips; k++) {
            const RunStep &s = job.steps[k];
            const uint32_t n = s.n;
            work.blend.resize(n * 8ull);
            float *blend = work.blend.data();
            std::memcpy(blend, in.positions + from * 4ull, n * 4ull * sizeof(float));
            for (uint32_t i = 0; i < n; i++) {
                float *normal = blend + (n + i) * 4ull;
                if (in.normals)
                    std::memcpy(normal, in.normals + (from + i) * 3ull, 3 * sizeof(float));
                else
                    normal[0] = normal[1] = normal[2] = 0.0f;
                normal[3] = in.tex_t[from + i];
            }
            stage_shape_blend(targets_of(s), n * 2, prepare.shape_weight, prepare.shape_lanes, blend);
            std::memcpy(work.row_positions.data() + from * 4ull, blend, n * 4ull * sizeof(float));
            for (uint32_t i = 0; i < n; i++) {
                const float *normal = blend + (n + i) * 4ull;
                std::memcpy(work.normals.data() + (from + i) * 3ull, normal, 3 * sizeof(float));
                work.tex_t[from + i] = normal[3];
            }
            from += n;
        }
        in.positions = work.row_positions.data();
        in.tex_t = work.tex_t.data();
        if (in.normals)
            in.normals = work.normals.data();
    }
    prepare.blend_colors = prepare.blend_shape = false;
    prepare.fours = fours_on;
    job.bad_joints = stage_prepare(work, in, count, prepare);
    in.pixel_light = false;
    auto room = [count](auto &array, size_t lanes = 1) {
        if (array.size() < count * lanes)
            array.resize(count * lanes);
    };
    room(job.device);
    room(job.triangles, 3);
    if (second_strip)
        room(job.second);
    room(work.row_flags);
    room(work.skip);
    room(work.beyond);
    if (two_strips)
        room(work.highlight);
    ZrGpuVertex *device = job.device.data(), *second = job.second.data();
    uint32_t *flags = work.row_flags.data(), *highlight = two_strips ? work.highlight.data() : nullptr;
    /* The reference: the stage of a strip on the whole row, then what the frame makes of its vertices. */
    auto by_one = [&](ZrGpuVertex *vertices, uint32_t *out_flags, uint32_t *out_highlight) {
        room(work.strip);
        room(work.clip);
        room(work.xyz, 3);
        if (own_second)
            room(work.second);
        stage_positions(in, count, work.strip.data(), work.clip.data(), nullptr, work.beyond.data(), work.xyz.data(),
                        job.unsnapped);
        stage_colors(in, count, work.clip.data(), work.strip.data(), out_highlight, own_second ? work.second.data() : nullptr);
        for (uint32_t i = 0; i < count; i++) {
            zr_frame_convert(&work.strip[i], &vertices[i]);
            std::memcpy(&vertices[i].x, &work.xyz[i * 3ull], 12);
            out_flags[i] = work.clip[i] | static_cast<uint32_t>(work.beyond[i]) << 1;
        }
        if (own_second)
            for (uint32_t i = 0; i < count; i++) {
                zr_frame_convert(&work.second[i], &second[i]);
                std::memcpy(&second[i].x, &work.xyz[i * 3ull], 12);
            }
    };
    const ColorSetup program = color_setup(in);
    const int kind = fours_on && !own_second && count >= 4 && four_fits(in) && !job.unsnapped ? four_kind(in, program, count)
                                                                                                : kFourNone;
    job.by_four = 0;
    bool colors_wait = false; /* until it is known which strips are drawn */
    if (kind != kFourNone) {
        four_positions(in, count, device, flags);
        colors_wait = job.drops && !four_checks();
        if (!colors_wait)
            four_colors(kind, in, program, count, flags, device, highlight);
        job.by_four = count;
        if (four_checks()) {
            static std::mutex one_at_a_time; /* the check's counts */
            std::lock_guard<std::mutex> lock(one_at_a_time);
            four_check(count, kind, device, flags, highlight, by_one, work.row_check, work.row_flags_check);
        }
    } else {
        by_one(device, flags, highlight);
    }
    /* The tests of the triangles, strip by strip: a strip's sides follow from the place of a triangle in it. */
    uint8_t *skip = work.skip.data();
    uint32_t any = 0;
    if (!pr.keep_beyond)
        for (uint32_t i = 0; i < count; i++)
            any |= flags[i];
    const bool guard = (any & 2u) != 0;
    if (guard)
        for (uint32_t i = 0; i < count; i++)
            work.beyond[i] = static_cast<uint16_t>(flags[i] >> 1);
    const bool skips = sides != ZR_SIDES_BOTH || in.plane_drop || in.facing_drop || guard;
    if (skips && sides == ZR_SIDES_BOTH)
        std::memset(skip, 0, count);
    job.rejected = job.culled = job.drawn = 0;
    uint32_t *const corners = job.triangles.data(), *end_of = corners;
    job.begins.clear();
    job.parts.clear();
    uint32_t held = 0; /* the vertices of the drawn strips */
    for (uint32_t k = 0, from = 0; k < strips; k++) {
        const uint32_t n = job.steps[k].n;
        if (job.drops && strip_outside(device + from, n, job.right, job.bottom)) {
            job.culled += n - 2;
            from += n;
            continue;
        }
        if (sides != ZR_SIDES_BOTH)
            stage_face_test(in, n, skip + from, from);
        if (in.plane_drop)
            stage_plane_drop(in, n, skip + from, from);
        if (in.facing_drop)
            stage_facing_drop(in, n, skip + from, from);
        if (guard)
            stage_ground_guard(in, n, work.beyond.data() + from, skip + from, pr.keep_sloped, from);
        uint32_t *const before = end_of;
        end_of = four_assemble(flags + from, skips ? skip + from : nullptr, n, from, end_of, job.rejected, job.culled);
        if (end_of != before) {
            job.drawn++;
            job.begins.push_back(static_cast<uint32_t>(before - corners));
            job.parts.push_back({from, n});
            held += n;
        }
        from += n;
    }
    job.corners = static_cast<size_t>(end_of - corners);
    if (colors_wait && job.drawn)
        row_colors(kind, in, program, count, flags, device, highlight, job.parts, held);
    /* The color before light of the vertices that are handed on, at the places they get below. A vertex outside the clip
     * volume has none, as in stage_surface: it is never drawn. */
    if (job.with_bases && job.drawn) {
        room(job.bases);
        const auto fill = [&](uint32_t *to, uint32_t from, uint32_t vertices) {
            for (uint32_t i = from; i < from + vertices; i++)
                *to++ = flags[i] & 1u ? 0u : base_color(in, i);
        };
        if (job.drops && held < count) {
            uint32_t *to = job.bases.data();
            for (const RowPart &part : job.parts) {
                fill(to, part.from, part.count);
                to += part.count;
            }
        } else {
            fill(job.bases.data(), 0, count);
        }
    }
    /* The vertices of the drawn strips move together, so that no others are handed on. */
    uint32_t left = count;
    if (job.drops && job.drawn && held < count) {
        left = 0;
        for (uint32_t k = 0; k < job.drawn; k++) {
            const RowPart part = job.parts[k];
            const uint32_t back = part.from - left;
            if (back) {
                std::memmove(device + left, device + part.from, part.count * sizeof(ZrGpuVertex));
                if (own_second)
                    std::memmove(second + left, second + part.from, part.count * sizeof(ZrGpuVertex));
                if (second_strip)
                    std::memmove(flags + left, flags + part.from, part.count * sizeof(uint32_t));
                if (highlight)
                    std::memmove(highlight + left, highlight + part.from, part.count * sizeof(uint32_t));
                uint32_t *const end = k + 1 == job.drawn ? end_of : corners + job.begins[k + 1];
                for (uint32_t *corner = corners + job.begins[k]; corner != end; corner++)
                    *corner -= back;
            }
            left += part.count;
        }
    }
    job.first_low = job.alpha_low = 255;
    job.first_high = job.alpha_high = 0;
    if (job.drawn && !second_strip && job.run->state.mask_write == ZR_MASK_FROM_ALPHA)
        for (uint32_t i = 0; i < left; i++)
            if (!(flags[i] & 1u)) {
                job.first_low = std::min<int>(job.first_low, device[i].a);
                job.first_high = std::max<int>(job.first_high, device[i].a);
            }
    if (!job.drawn || !second_strip)
        return;
    if (!own_second)
        for (uint32_t i = 0; i < left; i++) {
            second[i] = device[i];
            std::memcpy(&second[i].r, &highlight[i], 4);
        }
    for (uint32_t i = 0; i < left; i++) {
        if (flags[i] & 1u)
            continue;
        job.first_low = std::min<int>(job.first_low, device[i].a);
        job.first_high = std::max<int>(job.first_high, device[i].a);
        job.alpha_low = std::min<int>(job.alpha_low, second[i].a);
        job.alpha_high = std::max<int>(job.alpha_high, second[i].a);
    }
}

/* Whether first strips of these vertex alphas change nothing that their second strips leave to be seen: mixed in with an
 * alpha of 0, they leave the color as it is, and the second strip, drawn on the very same pixels, writes the alpha again.
 * Episode I's event scenes have hundreds of such pieces of glass, whose own surface is faded out under its highlight. */
bool first_unseen(const ZrState &first, const ZrState &second, int first_high) {
    return first_high == 0 && first.blend == ZR_BLEND_NORMAL && !first.depth_write && first.alpha_test == ZR_ATEST_ALWAYS &&
           first.mask_write == ZR_MASK_KEEP &&
           (first.texture.kind == ZR_TEXTURE_NONE || !first.texture_alpha || first.texture_function == ZR_TFX_MODULATE) &&
           second.alpha_test == ZR_ATEST_ALWAYS && second.depth_test == first.depth_test && !second.depth_write &&
           second.mask_test == first.mask_test && second.mask_write != ZR_MASK_FROM_ALPHA &&
           second.scissor_enable == first.scissor_enable &&
           (!first.scissor_enable || std::memcmp(second.scissor, first.scissor, sizeof(first.scissor)) == 0) &&
           ((second.color_mask & ZR_WRITE_A) || !(first.color_mask & ZR_WRITE_A));
}

/* Whether strips that take the mask from their alpha give the same picture when all pixels that set it are drawn before all
 * that clear it. The shadow on a ground does: it darkens a pixel by its alpha and clears the mask there, and one that sets
 * the mask has an alpha of 1, which darkens nothing. Where only pixels with the mask set are drawn, one that sets it found
 * it set already, so that the first strip that darkens a pixel is the only one in either order. Without that test two
 * strips show at a pixel only where they lie on the same spot of the ground, and take the same alpha from the shadow. */
bool darkens_once(const ZrState &state, int vertex_high) {
    /* A test that no pixel passes, and that keeps nothing but the depth of those that fail, is no test. */
    const bool all = (state.alpha_test == ZR_ATEST_ALWAYS && !state.depth_write) ||
                     (state.alpha_test == ZR_ATEST_NEVER && state.alpha_fail == ZR_AFAIL_COLOR_ONLY);
    return all && state.mask_write == ZR_MASK_FROM_ALPHA && state.mask_test != ZR_MASKTEST_WHERE_CLEAR &&
           state.blend == ZR_BLEND_DARKEN && vertex_high <= 128 &&
           (state.texture.kind == ZR_TEXTURE_NONE ||
            (state.texture.kind != ZR_TEXTURE_IMAGE && state.texture_function == ZR_TFX_MODULATE));
}

/* Draws a computed row into the frame. */
void emit_row(ZrFrame *f, Scene &scene, const RowJob &job, const RowResult &out) {
    ZrSceneStats &stats = scene.stats;
    ZrSceneItemRecord *record = job.record >= 0 ? &scene.records[static_cast<size_t>(job.record)] : nullptr;
    const PreparedRun &pr = *job.run;
    const uint32_t triangles_in = job.count - 2 * job.strips, drawn = out.drawn;
    stats.vertices_by_four += out.by_four;
    stats.triangles_rejected += out.rejected;
    stats.triangles_culled += out.culled;
    stats.triangles_out += triangles_in - out.rejected - out.culled;
    if (record)
        record->triangles_out += triangles_in - out.rejected - out.culled;
    if (out.bad_joints && first_report(kReportBadJoint, static_cast<uint32_t>(job.family)))
        zlog_write(log_channel(), ZLOG_WARN,
                   "'%s' of '%s' has %u joint references beyond the %d bone matrices of its item: they were left "
                   "out of the sums",
                   job.block->info.name, job.model->info.name, out.bad_joints, job.bone_count);
    if (!drawn)
        return;
    if (record)
        record->drawn = 1;
    const ZrState &state = pr.state;
    const bool second_strip = job.two_strips || pr.reflect || pr.six_second;
    /* One command for all where the order of the strips stays: each triangle is one draw of the state. With a second
     * strip that is a draw of its own, all first strips come before all second ones: the same picture where the first
     * strips cover what is behind them and write their depth, which the second ones are tested against. */
    const bool one_draw =
        (state.alpha_test == ZR_ATEST_ALWAYS || state.alpha_fail == ZR_AFAIL_KEEP) && state.mask_write != ZR_MASK_FROM_ALPHA;
    const ZrState &over = pr.second_state;
    const bool covers = state.alpha_test == ZR_ATEST_ALWAYS && state.depth_write && state.depth_test == ZR_DEPTH_GEQUAL &&
                        state.mask_test == ZR_MASKTEST_NONE && (state.color_mask & ZR_WRITE_RGB) == ZR_WRITE_RGB &&
                        (state.blend == ZR_BLEND_NONE || zr_frame_scene_opaque(&state, out.first_low, out.first_high));
    /* A second strip without an alpha test draws every pixel that its first one drew, so that the nearest strip has the
     * last word on the color, the alpha and the mask in either order. One with a test may leave a pixel of the
     * strip before with what a strip behind it wrote there: only the color may be written then. */
    const bool lies_over = !over.depth_write && over.depth_test == ZR_DEPTH_GEQUAL && over.mask_test == ZR_MASKTEST_NONE &&
                           (over.alpha_test == ZR_ATEST_ALWAYS ||
                            (over.alpha_fail == ZR_AFAIL_KEEP && over.mask_write == ZR_MASK_KEEP &&
                             (!(over.color_mask & ZR_WRITE_A) || (state.color_mask & ZR_WRITE_A))));
    static const bool joins = zr_phone_way("ZOHAR_ROW_JOINS");
    const bool unseen = joins && second_strip && first_unseen(state, over, out.first_high);
    const bool together = (one_draw && (!second_strip || (covers && lies_over))) || unseen ||
                          (joins && !second_strip && darkens_once(state, out.first_high));
    const uint32_t parts = together ? 1 : drawn;
    if (job.strips > 1) {
        stats.rows++;
        stats.rows_apart += together ? 0 : 1;
    }
    zr_frame_scene_item(f, job.record, job.family);
    const uint32_t *corners = out.triangles.data();
    const uint32_t *bases = job.with_bases ? out.bases.data() : nullptr;
    if (unseen) {
        zr_frame_scene_surface_outputs(f, false);
        zr_frame_scene_reflect(f, 0);
        zr_frame_scene_contact(f, 0);
        zr_frame_scene_lighting_number(f, 0);
        zr_frame_scene_state(f, &over);
        zr_frame_scene_row(f, out.second.data(), corners, static_cast<uint32_t>(out.corners), nullptr, bases);
        stats.draws += drawn;
        (pr.reflect ? stats.reflection_strips : stats.highlight_strips) += drawn;
        return;
    }
    for (uint32_t k = 0; k < parts; k++) {
        const size_t begin = together ? 0 : out.begins[k];
        const size_t end = together || k + 1 == drawn ? out.corners : out.begins[k + 1];
        zr_frame_scene_state(f, &state);
        zr_frame_scene_surface_outputs(f, job.surface_outputs);
        zr_frame_scene_reflect(f, pr.reflect_share);
        zr_frame_scene_contact(f, 0);
        zr_frame_scene_texture_levels(f, &job.levels);
        bool layered = false;
        if (second_strip)
            layered = zr_frame_scene_second(f, &over, 0, out.alpha_low, out.alpha_high, out.first_low, out.first_high);
        zr_frame_scene_row(f, out.device.data(), corners + begin, static_cast<uint32_t>(end - begin),
                           layered ? out.second.data() : nullptr, bases);
        zr_frame_scene_texture_levels(f, nullptr);
        zr_frame_scene_second(f, nullptr, 0);
        zr_frame_scene_surface_outputs(f, false);
        zr_frame_scene_reflect(f, 0);
        zr_frame_scene_lighting_number(f, 0);
        const uint32_t draws = together ? drawn : 1;
        stats.draws += draws;
        if (second_strip) {
            if (layered) {
                stats.second_layers += draws;
            } else {
                zr_frame_scene_state(f, &over);
                zr_frame_scene_row(f, out.second.data(), corners + begin, static_cast<uint32_t>(end - begin), nullptr,
                                   bases);
                stats.draws += draws;
            }
            (pr.reflect ? stats.reflection_strips : stats.highlight_strips) += draws;
        }
    }
}

/* ZOHAR_KEPT_CHECK=1: rows with a kept result are computed all the same and compared with it. For tests. */
bool kept_check_on() {
    static const bool on = [] {
        const char *value = std::getenv("ZOHAR_KEPT_CHECK");
        return value && value[0] == '1';
    }();
    return on;
}
void kept_check(const RowJob &job, bool second_strip) {
    static uint64_t checked = 0, wrong = 0;
    checked++;
    if (!row_same(job, *job.expected, second_strip, job.with_bases) && wrong++ == 0)
        zlog_write(log_channel(), ZLOG_ERROR, "a kept row of '%s' of '%s' differs from one computed again",
                   job.block->info.name, job.model->info.name);
    if (checked % 50000 == 0)
        zlog_write(log_channel(), ZLOG_INFO, "kept rows: %llu checked, %llu wrong", static_cast<unsigned long long>(checked),
                   static_cast<unsigned long long>(wrong));
}

/* The rows that wait, for the one frame that is being given items. Only the thread that builds the frame calls it. */
class RowJobs {
  public:
    /* The room for the next row, which the caller fills. */
    RowJob &next(ZrFrame *f, Scene &scene) {
        if (queued_ != drawn_ && frame_ != f)
            settle(frame_);
        if (queued_ - drawn_ == kJobs)
            draw_first();
        frame_ = f;
        scene_ = &scene;
        return jobs_[queued_ % kJobs];
    }

    /* Copies what the row's item points to. same_item: the last row was one of this item. */
    void keep_inputs(RowJob &job, bool same_item, int bones) {
        StageInput &in = job.in;
        if (!same_item || !shared_) {
            if (shared_used_ == shared_store_.size())
                shared_store_.emplace_back();
            RowShared &s = shared_store_[shared_used_++];
            shared_ = &s;
            if (bones > 0)
                s.bones.assign(job.prepare.bones, job.prepare.bones + static_cast<size_t>(bones) * 16);
            const auto copy = [](float *to, const float *from, size_t bytes) {
                if (from)
                    std::memcpy(to, from, bytes);
            };
            copy(s.rotation, in.reflection_rotation, sizeof(s.rotation));
            copy(s.projector, in.projector, sizeof(s.projector));
            copy(s.alpha_fade, in.alpha_fade, sizeof(s.alpha_fade));
            copy(s.plane_drop, in.plane_drop, sizeof(s.plane_drop));
            copy(s.facing_drop, in.facing_drop, sizeof(s.facing_drop));
        }
        const auto kept = [](const float *&pointer, const float *copy) {
            if (pointer)
                pointer = copy;
        };
        kept(in.reflection_rotation, shared_->rotation);
        kept(in.projector, shared_->projector);
        kept(in.alpha_fade, shared_->alpha_fade);
        kept(in.plane_drop, shared_->plane_drop);
        kept(in.facing_drop, shared_->facing_drop);
        if (bones > 0)
            job.prepare.bones = shared_->bones.data();
        /* The lights can be the run's own and change from run to run: they are kept again when they differ. */
        if (in.lights) {
            if (lights_used_ == 0 || std::memcmp(&lights_[lights_used_ - 1], in.lights, sizeof(ZrLightParams)) != 0) {
                if (lights_used_ == lights_.size())
                    lights_.emplace_back();
                std::memcpy(&lights_[lights_used_++], in.lights, sizeof(ZrLightParams));
            }
            in.lights = &lights_[lights_used_ - 1];
        }
    }

    /* The row is complete: it is computed and drawn from now on. */
    void queue() {
        static const bool waits = zr_phone_way("ZOHAR_ROW_JOBS");
        RowJob &job = jobs_[queued_ % kJobs];
        job.done.store(false, std::memory_order_relaxed);
        /* Only where the vertex stage runs on the processor. */
        const bool now = !waits || scene_->card_mode != ZR_VERTEX_STAGE_PRECISE;
        /* A kept row with none before it is drawn at once. */
        if (job.kept && empty()) {
            draw_kept(job);
            return;
        }
        if (!now && helpers_ < 0)
            start_helpers();
        queued_++;
        zr_scene_rows_of.store(frame_, std::memory_order_relaxed);
        ready_.store(queued_, std::memory_order_seq_cst);
        if (now) {
            settle(frame_);
            return;
        }
        /* A sleeping helper is called when a few rows wait for it, and once: the call takes this thread as long as half a
         * row, and a fifth of its time went into them when each row made one. It calls the other one itself (helper). What
         * nobody takes is computed here. */
        if (called_.load(std::memory_order_relaxed) == 0)
            call_helper();
        /* What is done and next in the order is drawn, so that its room is free again and still in the cache. */
        while (queued_ - drawn_ > kJobs / 2 && jobs_[drawn_ % kJobs].done.load(std::memory_order_acquire))
            draw_first();
    }

    /* Draws every row that waits. */
    void settle(ZrFrame *f) {
        if (queued_ == drawn_ || f != frame_ || drawing_)
            return;
        /* A game's thread comes here after zr_queue::finish, when rows of its last draws still wait. */
        const zr_queue::Directly now;
        while (queued_ != drawn_)
            draw_first();
        scene_->stats.row_settles++;
    }

    bool empty() const {
        return queued_ == drawn_;
    }

  private:
    /* Calls a helper where one sleeps that nobody called yet, and enough rows wait for it. */
    void call_helper() {
        const int called = called_.load(std::memory_order_relaxed);
        if (asleep_.load(std::memory_order_seq_cst) <= called ||
            ready_.load(std::memory_order_seq_cst) - taken_.load(std::memory_order_seq_cst) <
                kWorthACall * static_cast<uint32_t>(called + 1))
            return;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            called_.fetch_add(1, std::memory_order_relaxed);
        }
        wake_.notify_one();
    }

    static void note_result(const RowJob &job) {
        const bool second_strip = job.two_strips || job.run->reflect || job.run->six_second;
        if (job.expected)
            kept_check(job, second_strip);
        if (job.keep && kept_bytes < kKeptMost) {
            *job.keep = row_copy(job, second_strip, job.with_bases);
            kept_bytes += row_bytes(**job.keep);
        }
    }

    /* The item is the frame's present one, and no row waits. */
    void draw_kept(const RowJob &job) {
        const bool mode = zrt_float_mode_active();
        std::fenv_t before;
        if (!mode) {
            std::fegetenv(&before);
            zrt_float_mode_enter();
        }
        drawing_ = true;
        emit_row(frame_, *scene_, job, *job.kept);
        drawing_ = false;
        if (!mode)
            std::fesetenv(&before);
    }

    static constexpr uint32_t kJobs = 16;
    static constexpr uint32_t kWorthACall = 3; /* rows */

    /* Computes the oldest row that nobody has taken. False when there is none. */
    bool compute_one(StageWork &work) {
        uint32_t next = taken_.load(std::memory_order_acquire);
        while (next != ready_.load(std::memory_order_acquire)) {
            if (!taken_.compare_exchange_weak(next, next + 1, std::memory_order_acq_rel, std::memory_order_acquire))
                continue;
            RowJob &job = jobs_[next % kJobs];
            if (!job.kept)
                compute_row(work, job);
            job.done.store(true, std::memory_order_seq_cst);
            if (waiting_.load(std::memory_order_seq_cst)) {
                { std::lock_guard<std::mutex> lock(mutex_); }
                done_.notify_one();
            }
            return true;
        }
        return false;
    }

    /* Draws the row that is next in the order, computing on this thread what no other has begun. */
    void draw_first() {
        RowJob &job = jobs_[drawn_ % kJobs];
        const bool mode = zrt_float_mode_active();
        std::fenv_t before;
        if (!mode) {
            std::fegetenv(&before);
            zrt_float_mode_enter();
        }
        while (!job.done.load(std::memory_order_acquire)) {
            if (compute_one(own_))
                continue;
            for (int i = 0; i < kLooks && !job.done.load(std::memory_order_acquire); i++)
                relax();
            if (job.done.load(std::memory_order_acquire))
                break;
            std::unique_lock<std::mutex> lock(mutex_);
            waiting_.store(true, std::memory_order_seq_cst);
            done_.wait(lock, [&] { return job.done.load(std::memory_order_seq_cst); });
            waiting_.store(false, std::memory_order_seq_cst);
        }
        /* The calls below must not settle, and leave the frame's item as it was. */
        ZrFrame *f = frame_;
        zr_scene_rows_of.store(nullptr, std::memory_order_relaxed);
        drawing_ = true;
        int32_t item = -1;
        int family = -1;
        zr_frame_scene_item_now(f, &item, &family);
        emit_row(f, *scene_, job, job.kept ? *job.kept : job);
        if (job.keep || job.expected)
            note_result(job);
        zr_frame_scene_item(f, item, family);
        drawing_ = false;
        if (++drawn_ != queued_) {
            zr_scene_rows_of.store(f, std::memory_order_relaxed);
        } else {
            shared_used_ = lights_used_ = 0;
            shared_ = nullptr;
        }
        if (!mode)
            std::fesetenv(&before);
    }

    static void relax() {
#if defined(__aarch64__)
        __asm__ volatile("yield");
#elif defined(__SSE2__)
        _mm_pause();
#endif
    }

    /* Two threads beside the frame's own, where the processor has the cores: beside it go the render thread and, with the
     * queue (zr_queue.h), the game's. ZOHAR_ROW_WORKERS overrides the number. */
    void start_helpers() {
        const int cores = static_cast<int>(std::thread::hardware_concurrency());
        helpers_ = std::clamp(cores - (zr_queue::on_thread() ? 3 : 2), 0, 2);
        if (const char *value = std::getenv("ZOHAR_ROW_WORKERS"))
            helpers_ = std::clamp(std::atoi(value), 0, 7);
        for (int i = 0; i < helpers_; i++)
            std::thread([this, i] { helper(i); }).detach();
    }

    void helper(int number) {
        char name[16];
        std::snprintf(name, sizeof(name), "rows-%d", number);
        zp_thread_set_name(name);
        zp_perf_hint_thread(ZP_PERF_GAME);
        zrt_float_mode_enter();
        StageWork work;
        for (;;) {
            if (compute_one(work))
                continue;
            /* The next row of a scene comes within some microseconds. */
            for (int i = 0; i < kLooks && taken_.load(std::memory_order_relaxed) == ready_.load(std::memory_order_relaxed); i++)
                relax();
            if (taken_.load(std::memory_order_acquire) != ready_.load(std::memory_order_acquire))
                continue;
            std::unique_lock<std::mutex> lock(mutex_);
            asleep_.fetch_add(1, std::memory_order_seq_cst);
            /* A call is answered also when the rows it was for are gone by now. */
            wake_.wait(lock, [&] {
                return called_.load(std::memory_order_relaxed) > 0 ||
                       taken_.load(std::memory_order_seq_cst) != ready_.load(std::memory_order_seq_cst);
            });
            asleep_.fetch_sub(1, std::memory_order_seq_cst);
            if (called_.load(std::memory_order_relaxed) > 0)
                called_.fetch_sub(1, std::memory_order_relaxed);
            lock.unlock();
            call_helper();
        }
    }

    static constexpr int kLooks = 5000; /* some tens of microseconds, less than a thread takes to wake up */

    RowJob jobs_[kJobs];
    uint32_t queued_ = 0, drawn_ = 0; /* of the frame's thread */
    std::atomic<uint32_t> ready_{0}, taken_{0};
    ZrFrame *frame_ = nullptr;
    Scene *scene_ = nullptr;
    bool drawing_ = false;
    std::deque<RowShared> shared_store_;
    std::deque<ZrLightParams> lights_;
    size_t shared_used_ = 0, lights_used_ = 0;
    RowShared *shared_ = nullptr;
    StageWork own_;
    int helpers_ = -1;
    std::mutex mutex_;
    std::condition_variable wake_, done_;
    std::atomic<int> asleep_{0}, called_{0}; /* helpers, and those of them that were called and are not awake yet */
    std::atomic<bool> waiting_{false};
};

/* Never destroyed: its threads run until the process ends. */
RowJobs &row_jobs() {
    static RowJobs &one = *new RowJobs;
    return one;
}
