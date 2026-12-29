/* What the vertex stage gave for the rows of an item, kept while the item stands still (included by zr_scene.cpp). The
 * camera of a battle's menu and of many places does not move, and the scenery then goes through the stage with the same
 * inputs in every picture. An item whose inputs are the same bytes as in the pictures before it draws its rows from what
 * they gave then (draw_row, RowJobs). Of the thread that builds frames, as the prepared items are, which hold them. */

/* What the computation of a row gives (compute_row). */
struct RowResult {
    std::vector<ZrGpuVertex> device, second;
    std::vector<uint32_t> bases;     /* the colors before light of the vertices (base_color), where the row has them */
    std::vector<uint32_t> triangles; /* corners, 3 per triangle */
    std::vector<uint32_t> begins;    /* where the triangles of each drawn strip begin */
    size_t corners = 0;
    uint32_t drawn = 0, rejected = 0, culled = 0, bad_joints = 0, by_four = 0;
    int first_low = 255, first_high = 0, alpha_low = 255, alpha_high = 0;
};

/* The vertices that the triangles of a result reach to: their corners rise. */
size_t row_vertices(const RowResult &r) {
    return r.corners ? r.triangles[r.corners - 1] + 1ull : 0;
}

size_t row_bytes(const RowResult &r) {
    return sizeof(RowResult) + (r.device.capacity() + r.second.capacity()) * sizeof(ZrGpuVertex) +
           (r.bases.capacity() + r.triangles.capacity() + r.begins.capacity()) * sizeof(uint32_t);
}

/* A copy without the room that the work arrays have beyond the result. */
std::unique_ptr<RowResult> row_copy(const RowResult &r, bool second_strip, bool bases) {
    auto copy = std::make_unique<RowResult>();
    const auto vertices = static_cast<std::ptrdiff_t>(row_vertices(r));
    copy->device.assign(r.device.begin(), r.device.begin() + vertices);
    if (second_strip && vertices)
        copy->second.assign(r.second.begin(), r.second.begin() + vertices);
    if (bases && vertices)
        copy->bases.assign(r.bases.begin(), r.bases.begin() + vertices);
    copy->triangles.assign(r.triangles.begin(), r.triangles.begin() + static_cast<std::ptrdiff_t>(r.corners));
    copy->begins.assign(r.begins.begin(), r.begins.begin() + static_cast<std::ptrdiff_t>(r.drawn));
    copy->corners = r.corners;
    copy->drawn = r.drawn;
    copy->rejected = r.rejected;
    copy->culled = r.culled;
    copy->bad_joints = r.bad_joints;
    copy->by_four = r.by_four;
    copy->first_low = r.first_low;
    copy->first_high = r.first_high;
    copy->alpha_low = r.alpha_low;
    copy->alpha_high = r.alpha_high;
    return copy;
}

/* Whether two results draw the same: every byte that emit_row reads. */
bool row_same(const RowResult &a, const RowResult &b, bool second_strip, bool bases) {
    const size_t vertices = row_vertices(a);
    if (a.corners != b.corners || a.drawn != b.drawn || a.rejected != b.rejected || a.culled != b.culled ||
        a.bad_joints != b.bad_joints || a.by_four != b.by_four || a.first_low != b.first_low ||
        a.first_high != b.first_high || a.alpha_low != b.alpha_low || a.alpha_high != b.alpha_high ||
        vertices != row_vertices(b))
        return false;
    return !vertices || (std::memcmp(a.triangles.data(), b.triangles.data(), a.corners * sizeof(uint32_t)) == 0 &&
                         std::memcmp(a.begins.data(), b.begins.data(), a.drawn * sizeof(uint32_t)) == 0 &&
                         std::memcmp(a.device.data(), b.device.data(), vertices * sizeof(ZrGpuVertex)) == 0 &&
                         (!second_strip || std::memcmp(a.second.data(), b.second.data(), vertices * sizeof(ZrGpuVertex)) == 0) &&
                         (!bases || std::memcmp(a.bases.data(), b.bases.data(), vertices * sizeof(uint32_t)) == 0));
}

/* The memory of all kept results, and the most they may take: more items are then computed as ever. */
size_t kept_bytes = 0;
const size_t kKeptMost = 12u << 20;

/* One place of a prepared item in the picture. */
struct KeptItem {
    uint64_t key = 0;  /* ZrDrawItem.key */
    uint64_t used = 0; /* the frame (Scene.sequence) that took it last */
    float clip[16] = {};
    std::vector<uint8_t> inputs;                  /* kept_inputs, from still = 1 on */
    uint32_t still = 0;                           /* the pictures in a row with these inputs, 0: only clip is known */
    std::vector<std::unique_ptr<RowResult>> rows; /* by the run they begin with */

    KeptItem() = default;
    KeptItem(const KeptItem &) = delete;
    KeptItem &operator=(const KeptItem &) = delete;
    ~KeptItem() {
        forget();
    }
    void forget() {
        for (const std::unique_ptr<RowResult> &row : rows)
            if (row)
                kept_bytes -= row_bytes(*row);
        rows.clear();
    }
};
/* The same inputs so often in a row are taken for standing still: pictures between two logic frames may repeat one. */
const uint32_t kKeptStill = 3;
/* The places of one prepared item that are kept, and the pictures after which one that is gone gives its room. */
const size_t kKeptPlaces = 32;
const uint64_t kKeptAge = 8;
