/* The virtual file system: a stack of packs and folders, with worker threads for asynchronous reads. */
#include "zohar/zfs.h"

#include <xxhash.h>

#include "zohar/zlog.h"
#include "zohar/zp.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <list>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#include <io.h>
#include <sys/stat.h>
#define zfs_fseek _fseeki64
#define zfs_ftell _ftelli64
#else
#include <sys/stat.h>
#include <unistd.h>
#define zfs_fseek fseeko
#define zfs_ftell ftello
#endif

namespace {

struct StringHash {
    using is_transparent = void;
    size_t operator()(std::string_view sv) const noexcept { return std::hash<std::string_view>{}(sv); }
    size_t operator()(const std::string &s) const noexcept { return std::hash<std::string_view>{}(s); }
    size_t operator()(const char *s) const noexcept { return std::hash<std::string_view>{}(s); }
};

struct StringEqual {
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const noexcept { return a == b; }
};

using LooseMap = std::unordered_map<std::string, std::string, StringHash, StringEqual>;

struct Mount {
    int priority = 0;
    uint64_t order = 0; /* later mounts win among equal priorities */
    ZpkPack *pack = nullptr;
    std::string folder;
    uint32_t flags = 0;
    /* A mount of loose files by a table (zfs_mount_files): key to the file on disk. */
    std::shared_ptr<const LooseMap> table;
    /* Pre-indexed files of a folder mount: normalized relative key (with '/') to disk path. */
    std::shared_ptr<const LooseMap> folder_index;

    /* Returns the disk path pointer if this pre-indexed table/override mount holds game_path, or
     * computes a dynamic disk path into dynamic_out for unindexed zfs_mount_folder mounts. */
    const std::string *find_loose(const char *game_path, std::string &dynamic_out) const {
        if (table) {
            auto at = table->find(std::string_view(game_path));
            return at == table->end() ? nullptr : &at->second;
        }
        /* A key may not climb out of the folder. */
        if (std::strstr(game_path, ".."))
            return nullptr;
        const size_t len = std::strlen(game_path);
        const bool slashes = (flags & ZFS_FOLDER_SLASHES) != 0;
        const bool colons = (flags & ZFS_FOLDER_COLON_FOLDERS) != 0;
        if (folder_index) {
            if (folder_index->empty())
                return nullptr;
#if !defined(_WIN32) && !defined(__APPLE__)
            if (!slashes && !colons) {
                auto at = folder_index->find(std::string_view(game_path, len));
                return at == folder_index->end() ? nullptr : &at->second;
            }
#endif
            char stack_buf[1024];
            std::string heap_buf;
            char *dst = stack_buf;
            if (len > sizeof(stack_buf)) {
                heap_buf.resize(len);
                dst = heap_buf.data();
            }
            for (size_t i = 0; i < len; i++) {
                char c = game_path[i];
                if ((c == '\\' && slashes) || (c == ':' && colons))
                    c = '/';
#if defined(_WIN32) || defined(__APPLE__)
                else
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
#endif
                dst[i] = c;
            }
            auto at = folder_index->find(std::string_view(dst, len));
            return at == folder_index->end() ? nullptr : &at->second;
        }
        if (folder.empty())
            return nullptr;
        dynamic_out.clear();
        dynamic_out.reserve(folder.size() + len);
        dynamic_out.append(folder);
        for (size_t i = 0; i < len; i++) {
            const char c = game_path[i];
            dynamic_out.push_back(((c == '\\' && slashes) || (c == ':' && colons)) ? '/' : c);
        }
        return &dynamic_out;
    }
};

std::shared_ptr<LooseMap> index_folder(const std::string &folder) {
    namespace stdfs = std::filesystem;
    auto index = std::make_shared<LooseMap>();
    std::error_code ec;
    const stdfs::path root(folder);
    if (!stdfs::is_directory(root, ec))
        return index;
    for (stdfs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entry_ec;
        if (!it->is_regular_file(entry_ec))
            continue;
        const stdfs::path full = it->path();
        const stdfs::path rel = full.lexically_relative(root);
        std::string key = rel.generic_string();
        if (!key.empty()) {
#if defined(_WIN32) || defined(__APPLE__)
            for (char &c : key)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
#endif
            (*index)[std::move(key)] = full.string();
        }
    }
    return index;
}

bool open_regular_loose(const std::string &disk_path, std::FILE **out_file, int64_t *out_size) {
    std::FILE *f = std::fopen(disk_path.c_str(), "rb");
    if (!f)
        return false;
    bool regular = false;
    int64_t size = 0;
#ifdef _WIN32
    struct __stat64 st;
    if (_fstat64(_fileno(f), &st) == 0 && (st.st_mode & _S_IFMT) == _S_IFREG) {
        regular = true;
        size = st.st_size;
    }
#else
    struct stat st;
    if (fstat(fileno(f), &st) == 0 && S_ISREG(st.st_mode)) {
        regular = true;
        size = static_cast<int64_t>(st.st_size);
    }
#endif
    if (!regular) {
        std::fclose(f);
        return false;
    }
    *out_file = f;
    *out_size = size;
    return true;
}

} // namespace

struct ZfsFile {
    ZfsSystem *fs = nullptr;
    const ZpkPack *pack = nullptr;
    uint64_t index = 0;
    std::FILE *loose = nullptr;
    std::mutex loose_mutex;
    int64_t size = 0;
    uint32_t flags = 0;
};

struct ZfsJob {
    ZfsFile *file = nullptr;
    int64_t offset = 0, size = 0;
    void *out = nullptr;
    std::atomic<int64_t> done{0};
    std::atomic<int> state{0}; /* 0 running, 1 done, negative error */
    std::atomic<bool> cancel{false};
    std::mutex mutex;
    std::condition_variable finished;
};

/* A large read that several threads do together, a chunk of the pack each in turn. Whoever wants it takes part, and waits
 * at the end for the chunks that others have begun alone: a helper that comes too late finds nothing to do. */
struct SharedRead {
    const ZpkPack *pack = nullptr;
    uint64_t index = 0;
    int64_t offset = 0, size = 0;
    uint8_t *out = nullptr;
    std::mutex mutex;
    std::condition_variable finished;
    int64_t next = 0; /* so many bytes are given out */
    int reading = 0;
    int result = Z_OK;

    void take_part() {
        std::unique_lock<std::mutex> lock(mutex);
        while (next < size && result == Z_OK) {
            const int64_t at = next;
            /* Up to the chunk's end, so that no chunk is expanded twice. */
            const int64_t n = std::min<int64_t>(ZPK_CHUNK_SIZE - (offset + at) % ZPK_CHUNK_SIZE, size - at);
            next += n;
            reading++;
            lock.unlock();
            const int got = zpk_read(pack, index, static_cast<uint64_t>(offset + at), out + at, static_cast<size_t>(n));
            lock.lock();
            if (got != Z_OK)
                result = got;
            if (--reading == 0)
                finished.notify_all();
        }
    }
    int wait() {
        std::unique_lock<std::mutex> lock(mutex);
        finished.wait(lock, [this] { return reading == 0; });
        return result;
    }
};

/* The name of a twin's entry: its content key in hexadecimal digits. */
static std::string twin_name(const uint8_t key[16]) {
    char hex[33];
    for (int i = 0; i < 16; i++)
        std::snprintf(hex + i * 2, 3, "%02x", key[i]);
    return hex;
}

struct ZfsSystem {
    std::mutex mounts_mutex;   /* a mount may come while the game runs and opens files */
    std::vector<Mount> mounts; /* sorted, first match wins */
    uint64_t next_order = 0;
    std::atomic<uint32_t> disc_tag{0};
    std::atomic<bool> complete_at_poll{false};

    std::vector<std::thread> workers;
    std::mutex queue_mutex;
    std::condition_variable queue_signal;
    std::deque<ZfsJob *> queue;
    bool stopping = false;

    std::mutex twin_mutex;
    struct Twin {
        std::vector<uint8_t> data;
        int users = 0;
        uint64_t mounted = 0;                   /* ZfsSystem::mounted when it was read */
        bool ahead = false;                     /* read ahead, and not opened since */
        std::list<std::string>::iterator place; /* in idle, while users is 0 */
    };
    std::unordered_map<std::string, Twin> twins;
    /* The game path of each content hash of the packs (zfs_path_of_content), made at its first use. */
    std::mutex content_mutex;
    bool content_ready = false;
    std::unordered_map<std::string, std::string> content_paths;
    std::unordered_map<const void *, std::string> twin_by_pointer;
    /* zfs_keep_twins. idle: the twins without a user, the last released one at the end. being_read: those that a worker
     * or zfs_twin_open reads, without the mutex; whoever else wants one waits for twin_read. mounted: counts the changes of the mounts, so
     * that what was read before one is not kept after it. */
    size_t keep_bytes = 0;
    bool read_ahead = false;
    std::list<std::string> idle;
    size_t idle_bytes = 0;
    std::unordered_set<std::string> being_read;
    std::condition_variable twin_read;
    uint64_t mounted = 0;
    ZfsTwinCounters counters = {};
    /* The files whose twins are read ahead, under queue_mutex: by one worker at a time, so that another is free for what
     * the game waits for. */
    std::deque<std::string> ahead;
    bool reading_ahead = false;
    std::deque<std::shared_ptr<SharedRead>> shared; /* reads that want helpers, under queue_mutex */
    static constexpr int64_t kSharedSize = 1 << 20; /* from this size on a read is shared */

    /* A read of a file, which the workers help with when it is a large one (zfs_keep_twins). */
    int read_file(ZfsFile *file, int64_t offset, void *out, int64_t size) {
        if (offset < 0 || size < 0 || offset > file->size || size > file->size - offset)
            return Z_ERROR_RANGE;
        if (!file->pack) {
            std::lock_guard<std::mutex> lock(file->loose_mutex);
            if (zfs_fseek(file->loose, offset, SEEK_SET) != 0)
                return Z_ERROR_IO;
            return std::fread(out, 1, static_cast<size_t>(size), file->loose) == static_cast<size_t>(size) ? Z_OK
                                                                                                          : Z_ERROR_IO;
        }
        if (size < kSharedSize || (file->flags & ZPK_ENTRY_RAW) || !share_reads.load(std::memory_order_relaxed))
            return zpk_read(file->pack, file->index, static_cast<uint64_t>(offset), out, static_cast<size_t>(size));
        const auto read = std::make_shared<SharedRead>();
        read->pack = file->pack;
        read->index = file->index;
        read->offset = offset;
        read->size = size;
        read->out = static_cast<uint8_t *>(out);
        {
            std::lock_guard<std::mutex> lock(queue_mutex);
            shared.insert(shared.end(), workers.size(), read);
        }
        queue_signal.notify_all();
        read->take_part();
        return read->wait();
    }
    std::atomic<bool> share_reads{false};

    /* The rest under twin_mutex. */
    void forget_twin(const std::string &hex) {
        const auto it = twins.find(hex);
        idle.erase(it->second.place);
        idle_bytes -= it->second.data.size();
        twin_by_pointer.erase(it->second.data.data());
        twins.erase(it);
    }
    void keep_twin(std::unordered_map<std::string, Twin>::iterator it) {
        it->second.place = idle.insert(idle.end(), it->first);
        idle_bytes += it->second.data.size();
        while (idle_bytes > keep_bytes)
            forget_twin(std::string(idle.front()));
    }
    void mounts_changed() {
        std::lock_guard<std::mutex> lock(twin_mutex);
        mounted++;
        while (!idle.empty())
            forget_twin(std::string(idle.front()));
    }

    void mount(Mount m) {
        {
            std::lock_guard<std::mutex> lock(mounts_mutex);
            m.order = next_order++;
            mounts.push_back(std::move(m));
            sort_mounts();
        }
        mounts_changed(); /* without the other mutex: a twin is opened with both, the other way round */
    }

    void read_twin_ahead(const std::string &path) {
        ZfsFile *name = zfs_open(this, ("twin:" + path).c_str());
        if (!name)
            return;
        uint8_t key[16];
        const bool named = zfs_size(name) == 16 && zfs_read(name, 0, key, 16) == Z_OK;
        zfs_close(name);
        if (!named)
            return;
        const std::string hex = twin_name(key);
        uint64_t before;
        {
            std::lock_guard<std::mutex> lock(twin_mutex);
            if (twins.count(hex) || !being_read.insert(hex).second)
                return;
            before = mounted;
        }
        Twin twin;
        bool whole = false;
        if (ZfsFile *file = zfs_open(this, hex.c_str())) {
            /* One that would push out all the others is left to whoever wants it. */
            if (zfs_size(file) > 0 && static_cast<uint64_t>(zfs_size(file)) <= keep_bytes / 2) {
                twin.data.resize(static_cast<size_t>(zfs_size(file)));
                whole = read_file(file, 0, twin.data.data(), zfs_size(file)) == Z_OK;
            }
            zfs_close(file);
        }
        {
            std::lock_guard<std::mutex> lock(twin_mutex);
            being_read.erase(hex);
            if (whole && mounted == before) {
                twin.ahead = true;
                twin.mounted = before;
                const auto it = twins.emplace(hex, std::move(twin)).first;
                twin_by_pointer[it->second.data.data()] = hex;
                keep_twin(it);
            }
        }
        twin_read.notify_all();
    }

    void sort_mounts() {
        std::stable_sort(mounts.begin(), mounts.end(), [](const Mount &a, const Mount &b) {
            if (a.priority != b.priority)
                return a.priority > b.priority;
            return a.order > b.order;
        });
    }

    /* The name of a pack's file among the twins, for a read of the whole of it. Empty for the others: parts, loose files,
     * those a pack stores as they are (the movies), and what is small or would push out too much. */
    std::string kept_name(const ZfsFile *file, int64_t offset, int64_t size) {
        if (!file->pack || (file->flags & ZPK_ENTRY_RAW) || offset != 0 || size != file->size || size < 65536 ||
            static_cast<uint64_t>(size) > keep_bytes / 4)
            return {};
        char name[64];
        std::snprintf(name, sizeof(name), "file:%p:%llu", static_cast<const void *>(file->pack),
                      static_cast<unsigned long long>(file->index));
        return name;
    }
    bool take_kept_file(const std::string &name, void *out) {
        const Twin *twin;
        {
            std::lock_guard<std::mutex> lock(twin_mutex);
            const auto it = twins.find(name);
            if (it == twins.end())
                return false;
            counters.files_kept++;
            if (it->second.users++ == 0) {
                idle.erase(it->second.place);
                idle_bytes -= it->second.data.size();
            }
            twin = &it->second; /* stays while it has a user */
        }
        std::memcpy(out, twin->data.data(), twin->data.size());
        zfs_twin_release(this, twin->data.data());
        return true;
    }
    void keep_file(const std::string &name, std::vector<uint8_t> bytes, uint64_t before) {
        Twin twin;
        twin.data = std::move(bytes);
        twin.mounted = before;
        std::lock_guard<std::mutex> lock(twin_mutex);
        if (mounted != before || twins.count(name))
            return;
        const auto it = twins.emplace(name, std::move(twin)).first;
        twin_by_pointer[it->second.data.data()] = name;
        keep_twin(it);
    }

    void run_job(ZfsJob *job) {
        uint64_t before = 0;
        std::string name;
        {
            std::lock_guard<std::mutex> lock(twin_mutex);
            before = mounted;
            if (keep_bytes > 0)
                name = kept_name(job->file, job->offset, job->size);
        }
        /* Read in pieces so progress is visible and a cancel takes effect soon. */
        const int64_t piece = ZPK_CHUNK_SIZE;
        int result = Z_OK;
        int64_t done = 0;
        if (!name.empty() && take_kept_file(name, job->out)) {
            done = job->size;
            job->done.store(done);
            name.clear();
        }
        std::vector<uint8_t> copy;
        if (!name.empty())
            copy.reserve(static_cast<size_t>(job->size));
        while (done < job->size && result == Z_OK && !job->cancel.load()) {
            /* Two chunks for each thread that may help, and still a progress now and then. */
            int64_t n = std::min(share_reads.load(std::memory_order_relaxed) ? kSharedSize : piece, job->size - done);
            result = read_file(job->file, job->offset + done, static_cast<uint8_t *>(job->out) + done, n);
            if (result == Z_OK) {
                /* Before the progress tells of it: the game may use and change the bytes from then on. */
                if (!name.empty())
                    copy.insert(copy.end(), static_cast<const uint8_t *>(job->out) + done,
                                static_cast<const uint8_t *>(job->out) + done + n);
                done += n;
                job->done.store(done);
            }
        }
        if (result == Z_OK && job->cancel.load() && done < job->size)
            result = Z_ERROR_BUSY;
        if (!name.empty() && result == Z_OK)
            keep_file(name, std::move(copy), before);
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->state.store(result == Z_OK ? 1 : result);
            job->finished.notify_all(); /* with the mutex: whoever waited may delete the job as soon as it is free */
        }
    }

    void worker() {
        for (;;) {
            ZfsJob *job = nullptr;
            std::string path;
            std::shared_ptr<SharedRead> read;
            {
                std::unique_lock<std::mutex> lock(queue_mutex);
                queue_signal.wait(lock, [&] {
                    return stopping || !shared.empty() || !queue.empty() || (!ahead.empty() && !reading_ahead);
                });
                if (!shared.empty()) { /* first: somebody waits for it at this moment */
                    read = std::move(shared.front());
                    shared.pop_front();
                } else if (!queue.empty()) {
                    job = queue.front();
                    queue.pop_front();
                } else if (stopping) {
                    return;
                } else {
                    path = std::move(ahead.front());
                    ahead.pop_front();
                    reading_ahead = true;
                }
            }
            if (read) {
                read->take_part();
            } else if (job) {
                run_job(job);
            } else {
                read_twin_ahead(path);
                std::lock_guard<std::mutex> lock(queue_mutex);
                reading_ahead = false; /* this worker looks at the rest itself */
            }
        }
    }
};

ZfsSystem *zfs_create(int worker_threads) {
    ZfsSystem *fs = new ZfsSystem();
    if (worker_threads < 1)
        worker_threads = 1;
    for (int i = 0; i < worker_threads; i++)
        fs->workers.emplace_back([fs, i] {
            char name[16];
            std::snprintf(name, sizeof(name), "files-%d", i);
            zp_thread_set_name(name);
            fs->worker();
        });
    return fs;
}

void zfs_destroy(ZfsSystem *fs) {
    if (!fs)
        return;
    {
        std::lock_guard<std::mutex> lock(fs->queue_mutex);
        fs->stopping = true;
    }
    fs->queue_signal.notify_all();
    for (std::thread &t : fs->workers)
        t.join();
    for (Mount &m : fs->mounts)
        zpk_close(m.pack);
    delete fs;
}

int zfs_mount_pack(ZfsSystem *fs, const char *pack_path, int priority, ZpkPack **out) {
    int error = Z_OK;
    ZpkPack *pack = zpk_open(pack_path, &error);
    if (!pack)
        return error;
    Mount m;
    m.priority = priority;
    m.pack = pack;
    fs->mount(m);
    if (out)
        *out = pack;
    return Z_OK;
}

int zfs_mount_folder(ZfsSystem *fs, const char *folder, int priority, uint32_t flags) {
    Mount m;
    m.priority = priority;
    m.folder = folder;
    if (!m.folder.empty() && m.folder.back() != '/' && m.folder.back() != '\\')
        m.folder += '/';
    m.flags = flags;
    /* Leave zfs_mount_folder unindexed so files added to the folder after mount remain visible;
     * static mod folders mounted via zfs_mount_override are pre-indexed. */
    fs->mount(std::move(m));
    return Z_OK;
}

int zfs_mount_override(ZfsSystem *fs, const char *path, int priority, ZfsOverrideInfo *info) {
    namespace stdfs = std::filesystem;
    std::error_code ec;
    const stdfs::path where(path);
    stdfs::file_status status = stdfs::status(where, ec);
    if (ec || !stdfs::exists(status))
        return Z_ERROR_NOT_FOUND;
    ZfsOverrideInfo found = {};
    if (stdfs::is_directory(status)) {
        found.folder = true;
        Mount m;
        m.priority = priority;
        m.folder = path;
        if (!m.folder.empty() && m.folder.back() != '/' && m.folder.back() != '\\')
            m.folder += '/';
        m.flags = ZFS_FOLDER_SLASHES | ZFS_FOLDER_COLON_FOLDERS;
        m.folder_index = index_folder(m.folder);
        found.entry_count = m.folder_index->size();
        {
            fs->mount(std::move(m));
        }
        if (info)
            *info = found;
        return Z_OK;
    }
    /* Every entry is checked against its content hash before the pack is mounted, so a damaged
     * override is refused whole instead of failing a read of the game later. */
    int result = Z_OK;
    ZpkPack *pack = zpk_open(path, &result);
    if (!pack)
        return result;
    found.entry_count = zpk_entry_count(pack);
    if (found.entry_count > 1) {
        const unsigned hw = std::thread::hardware_concurrency();
        const size_t thread_count =
            std::min<size_t>(std::min<size_t>(hw ? hw : 4u, 16u), static_cast<size_t>(found.entry_count));
        std::atomic<uint64_t> next_index{0};
        std::atomic<int> first_error{Z_OK};
        auto worker = [&]() {
            for (;;) {
                if (first_error.load(std::memory_order_relaxed) != Z_OK)
                    return;
                const uint64_t i = next_index.fetch_add(1, std::memory_order_relaxed);
                if (i >= found.entry_count)
                    return;
                const int r = zpk_verify_entry(pack, i);
                if (r != Z_OK) {
                    int expected = Z_OK;
                    first_error.compare_exchange_strong(expected, r, std::memory_order_relaxed);
                    return;
                }
            }
        };
        std::vector<std::thread> threads;
        threads.reserve(thread_count - 1);
        for (size_t t = 1; t < thread_count; t++)
            threads.emplace_back(worker);
        worker();
        for (std::thread &t : threads)
            t.join();
        result = first_error.load(std::memory_order_relaxed);
    } else if (found.entry_count == 1) {
        result = zpk_verify_entry(pack, 0);
    }
    if (result != Z_OK) {
        zpk_close(pack);
        return result;
    }
    Mount m;
    m.priority = priority;
    m.pack = pack;
    fs->mount(std::move(m));
    if (info)
        *info = found;
    return Z_OK;
}

int zfs_mount_files(ZfsSystem *fs, const char *const *keys, const char *const *paths, size_t count, int priority) {
    if (!fs || (count && (!keys || !paths)))
        return Z_ERROR_INVALID_ARGUMENT;
    auto table = std::make_shared<LooseMap>();
    table->reserve(count);
    for (size_t i = 0; i < count; i++)
        (*table)[keys[i]] = paths[i];
    Mount m;
    m.priority = priority;
    m.table = std::move(table);
    fs->mount(std::move(m));
    return Z_OK;
}

void zfs_set_disc(ZfsSystem *fs, uint32_t disc_tag) {
    fs->disc_tag.store(disc_tag);
}

ZfsFile *zfs_open(ZfsSystem *fs, const char *game_path) {
    return zfs_open_layer(fs, game_path, 0);
}

ZfsFile *zfs_open_layer(ZfsSystem *fs, const char *game_path, int depth) {
    uint32_t tag = fs->disc_tag.load();
    std::lock_guard<std::mutex> lock(fs->mounts_mutex);
    for (const Mount &m : fs->mounts) {
        if (m.pack) {
            int64_t index = zpk_find(m.pack, game_path, tag);
            if (index < 0)
                continue;
            if (depth-- > 0)
                continue;
            ZpkEntryInfo info;
            zpk_entry_info(m.pack, static_cast<uint64_t>(index), &info);
            ZfsFile *file = new ZfsFile();
            file->fs = fs;
            file->pack = m.pack;
            file->index = static_cast<uint64_t>(index);
            file->size = static_cast<int64_t>(info.size);
            file->flags = info.flags;
            return file;
        }
        /* A loose file. Pre-indexed table/override mounts avoid stat syscalls on misses;
         * dynamic folder mounts probe directly and validate regular file + size via fstat/_fstat64. */
        std::string dynamic_path;
        const std::string *path = m.find_loose(game_path, dynamic_path);
        if (!path)
            continue;
        std::FILE *f = nullptr;
        int64_t file_size = 0;
        if (!open_regular_loose(*path, &f, &file_size))
            continue;
        if (depth-- > 0) {
            std::fclose(f);
            continue;
        }
        ZfsFile *file = new ZfsFile();
        file->fs = fs;
        file->loose = f;
        file->size = file_size;
        return file;
    }
    return nullptr;
}

bool zfs_mount_priority(ZfsSystem *fs, const char *game_path, int *priority) {
    if (!fs || !game_path)
        return false;
    uint32_t tag = fs->disc_tag.load();
    std::lock_guard<std::mutex> lock(fs->mounts_mutex);
    for (const Mount &m : fs->mounts) {
        bool found = false;
        if (m.pack) {
            found = zpk_find(m.pack, game_path, tag) >= 0;
        } else {
            std::string dynamic_path;
            const std::string *path = m.find_loose(game_path, dynamic_path);
            if (path) {
                std::error_code ec;
                found = std::filesystem::is_regular_file(*path, ec);
            }
        }
        if (found) {
            if (priority)
                *priority = m.priority;
            return true;
        }
    }
    return false;
}

bool zfs_has_extension(ZfsSystem *fs, const char *extension, int min_priority) {
    if (!fs || !extension || !*extension)
        return false;
    const size_t tail = std::strlen(extension);
    auto ends_with = [&](const char *name, size_t length) {
        if (length < tail)
            return false;
        for (size_t i = 0; i < tail; i++)
            if (std::tolower(static_cast<unsigned char>(name[length - tail + i])) !=
                std::tolower(static_cast<unsigned char>(extension[i])))
                return false;
        return true;
    };
    std::lock_guard<std::mutex> lock(fs->mounts_mutex);
    for (const Mount &m : fs->mounts) {
        if (m.priority < min_priority)
            continue;
        if (m.pack) {
            const uint64_t count = zpk_entry_count(m.pack);
            for (uint64_t i = 0; i < count; i++) {
                ZpkEntryInfo info;
                if (zpk_entry_info(m.pack, i, &info) == Z_OK && ends_with(info.key, std::strlen(info.key)))
                    return true;
            }
            continue;
        }
        if (m.table) {
            for (const auto &entry : *m.table)
                if (ends_with(entry.first.c_str(), entry.first.size()))
                    return true;
            continue;
        }
        if (m.folder_index) {
            for (const auto &entry : *m.folder_index)
                if (ends_with(entry.first.c_str(), entry.first.size()))
                    return true;
            continue;
        }
        if (!m.folder.empty()) {
            namespace stdfs = std::filesystem;
            std::error_code ec;
            for (stdfs::recursive_directory_iterator it(m.folder, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code entry_ec;
                if (!it->is_regular_file(entry_ec))
                    continue;
                const std::string name = it->path().filename().string();
                if (ends_with(name.c_str(), name.size()))
                    return true;
            }
        }
    }
    return false;
}

bool zfs_content_hash(ZfsSystem *fs, const char *game_path, uint8_t hash[16]) {
    ZfsFile *file = fs && game_path ? zfs_open(fs, game_path) : nullptr;
    if (!file)
        return false;
    bool found = false;
    if (file->pack) {
        ZpkEntryInfo info;
        found = zpk_entry_info(file->pack, file->index, &info) == Z_OK;
        if (found)
            std::memcpy(hash, info.content_hash, 16);
    }
    zfs_close(file);
    return found;
}

bool zfs_path_of_content(ZfsSystem *fs, const uint8_t key[16], char *out, size_t size) {
    if (out && size)
        out[0] = 0;
    if (!fs || !key || !out || !size)
        return false;
    std::lock_guard<std::mutex> lock(fs->content_mutex);
    if (!fs->content_ready) {
        std::lock_guard<std::mutex> mounts(fs->mounts_mutex);
        /* The mounts in order, highest first: the first path of a hash is the one zfs_open gives. */
        for (const Mount &m : fs->mounts) {
            if (!m.pack)
                continue;
            const uint64_t count = zpk_entry_count(m.pack);
            for (uint64_t i = 0; i < count; i++) {
                ZpkEntryInfo info;
                if (zpk_entry_info(m.pack, i, &info) == Z_OK)
                    fs->content_paths.emplace(std::string(reinterpret_cast<const char *>(info.content_hash), 16),
                                              info.key);
            }
        }
        fs->content_ready = true;
    }
    auto at = fs->content_paths.find(std::string(reinterpret_cast<const char *>(key), 16));
    if (at == fs->content_paths.end() || at->second.size() >= size)
        return false;
    std::memcpy(out, at->second.c_str(), at->second.size() + 1);
    return true;
}

int64_t zfs_size(ZfsFile *file) {
    return file->size;
}

uint32_t zfs_flags(ZfsFile *file) {
    return file->flags;
}

int zfs_read(ZfsFile *file, int64_t offset, void *out, int64_t size) {
    ZfsSystem *fs = file->fs;
    if (!fs->share_reads.load(std::memory_order_relaxed))
        return fs->read_file(file, offset, out, size);
    std::string name;
    uint64_t before = 0;
    if (size >= 65536) {
        std::lock_guard<std::mutex> lock(fs->twin_mutex);
        before = fs->mounted;
        name = fs->kept_name(file, offset, size);
    }
    if (!name.empty() && fs->take_kept_file(name, out))
        return Z_OK;
    const int result = fs->read_file(file, offset, out, size);
    if (!name.empty() && result == Z_OK) {
        const uint8_t *bytes = static_cast<const uint8_t *>(out);
        fs->keep_file(name, std::vector<uint8_t>(bytes, bytes + size), before);
    }
    return result;
}

void zfs_close(ZfsFile *file) {
    if (!file)
        return;
    if (file->loose)
        std::fclose(file->loose);
    delete file;
}

ZfsJob *zfs_read_async(ZfsFile *file, int64_t offset, void *out, int64_t size) {
    ZfsJob *job = new ZfsJob();
    job->file = file;
    job->offset = offset;
    job->size = size;
    job->out = out;
    ZfsSystem *fs = file->fs;
    {
        std::lock_guard<std::mutex> lock(fs->queue_mutex);
        fs->queue.push_back(job);
        ZpkEntryInfo info;
        if (fs->read_ahead && offset == 0 && file->pack && zpk_entry_info(file->pack, file->index, &info) == Z_OK)
            fs->ahead.push_back(info.key);
    }
    fs->queue_signal.notify_all();
    return job;
}

void zfs_set_reads_complete_at_poll(ZfsSystem *fs, bool enabled) {
    fs->complete_at_poll.store(enabled);
}

int zfs_job_poll(ZfsJob *job, int64_t *bytes_done) {
    if (job->file->fs->complete_at_poll.load())
        zfs_job_wait(job);
    if (bytes_done)
        *bytes_done = job->done.load();
    return job->state.load();
}

int zfs_job_wait(ZfsJob *job) {
    std::unique_lock<std::mutex> lock(job->mutex);
    job->finished.wait(lock, [&] { return job->state.load() != 0; });
    int state = job->state.load();
    return state == 1 ? Z_OK : state;
}

void zfs_job_cancel(ZfsJob *job) {
    /* A deterministic run lets the read finish: how much of it a cancel would leave written
     * depends on how far the worker got, and those bytes stay in the game's memory. */
    if (job->file->fs->complete_at_poll.load())
        return;
    job->cancel.store(true);
}

void zfs_job_release(ZfsJob *job) {
    if (!job)
        return;
    zfs_job_wait(job);
    delete job;
}

ZfsFile *zfs_twin_open_file(ZfsSystem *fs, const uint8_t key[16]) {
    return zfs_open(fs, twin_name(key).c_str());
}

void zfs_keep_twins(ZfsSystem *fs, size_t keep_bytes, bool ahead) {
    std::lock_guard<std::mutex> lock(fs->twin_mutex);
    std::lock_guard<std::mutex> queue(fs->queue_mutex);
    fs->keep_bytes = keep_bytes;
    fs->read_ahead = ahead && keep_bytes > 0;
    fs->share_reads.store(keep_bytes > 0);
}

void zfs_twin_counters(ZfsSystem *fs, ZfsTwinCounters *out) {
    std::lock_guard<std::mutex> lock(fs->twin_mutex);
    *out = fs->counters;
    out->kept_bytes = fs->idle_bytes;
}

int zfs_twin_open(ZfsSystem *fs, const uint8_t key[16], const void **data, size_t *size) {
    const std::string hex = twin_name(key);
    std::unique_lock<std::mutex> lock(fs->twin_mutex);
    fs->twin_read.wait(lock, [&] { return !fs->being_read.count(hex); });
    fs->counters.opened++;
    auto it = fs->twins.find(hex);
    if (it == fs->twins.end()) {
        /* Without the mutex, which the workers take for the reads of others. */
        fs->being_read.insert(hex);
        ZfsSystem::Twin twin;
        twin.mounted = fs->mounted;
        lock.unlock();
        int result = Z_ERROR_NOT_FOUND;
        if (ZfsFile *file = zfs_open(fs, hex.c_str())) {
            twin.data.resize(static_cast<size_t>(file->size));
            result = fs->read_file(file, 0, twin.data.data(), file->size);
            zfs_close(file);
        }
        lock.lock();
        fs->being_read.erase(hex);
        fs->twin_read.notify_all();
        if (result != Z_OK)
            return result;
        it = fs->twins.emplace(hex, std::move(twin)).first;
        fs->twin_by_pointer[it->second.data.data()] = hex;
    } else if (it->second.users == 0) {
        fs->idle.erase(it->second.place);
        fs->idle_bytes -= it->second.data.size();
        (it->second.ahead ? fs->counters.found_ahead : fs->counters.found_kept)++;
        it->second.ahead = false;
    }
    it->second.users++;
    *data = it->second.data.data();
    *size = it->second.data.size();
    return Z_OK;
}

void zfs_twin_release(ZfsSystem *fs, const void *data) {
    std::lock_guard<std::mutex> lock(fs->twin_mutex);
    auto by_pointer = fs->twin_by_pointer.find(data);
    if (by_pointer == fs->twin_by_pointer.end())
        return;
    auto it = fs->twins.find(by_pointer->second);
    if (it == fs->twins.end() || it->second.users <= 0 || --it->second.users > 0)
        return;
    if (!it->second.data.empty() && it->second.data.size() <= fs->keep_bytes && it->second.mounted == fs->mounted) {
        fs->keep_twin(it);
        return;
    }
    fs->twins.erase(it);
    fs->twin_by_pointer.erase(by_pointer);
}

void zfs_content_key(const void *data, size_t size, uint8_t key[16]) {
    XXH128_canonical_t canonical;
    XXH128_canonicalFromHash(&canonical, XXH3_128bits(data, size));
    std::memcpy(key, canonical.digest, 16);
}
