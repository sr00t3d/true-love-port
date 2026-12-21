#include "resource_service.hpp"
#include "dat_reader.hpp"
#include <algorithm>
#include <cctype>
#include <set>
#include <stdexcept>

// Allocation limits: the real corpus is at most 640x400, with members of
// up to ~207 KB (MIDI). The caps below are generous for the game and still
// reject a corrupted resource without an absurd allocation.
static constexpr size_t kMaxMemberBytes = 16u * 1024 * 1024;
static constexpr uint32_t kMaxDimension = 4096;
static constexpr size_t kMaxPixels = 4u * 1024 * 1024;

template <typename T>
static ResourceResult<T> fail(ResourceErrorKind kind, std::string message) {
    ResourceResult<T> r;
    r.error = ResourceError{kind, std::move(message)};
    return r;
}
template <typename T>
static ResourceResult<T> succeed(T value) {
    ResourceResult<T> r;
    r.value = std::move(value);
    return r;
}

static uint16_t le16(const std::vector<uint8_t>& d, size_t p) {
    return uint16_t(d[p] | (uint16_t(d[p + 1]) << 8));
}
static uint32_t le32(const std::vector<uint8_t>& d, size_t p) {
    return uint32_t(d[p]) | (uint32_t(d[p + 1]) << 8) |
           (uint32_t(d[p + 2]) << 16) | (uint32_t(d[p + 3]) << 24);
}
static uint16_t be16(const std::vector<uint8_t>& d, size_t p) {
    return uint16_t((uint16_t(d[p]) << 8) | d[p + 1]);
}
static uint32_t be32(const std::vector<uint8_t>& d, size_t p) {
    return (uint32_t(d[p]) << 24) | (uint32_t(d[p + 1]) << 16) |
           (uint32_t(d[p + 2]) << 8) | uint32_t(d[p + 3]);
}
static std::string upper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return char(std::toupper(c)); });
    return s;
}
static std::string withExtension(std::string name, const char* ext) {
    name = upper(std::move(name));
    const std::string e = ext;
    if (name.size() < e.size() ||
        name.compare(name.size() - e.size(), e.size(), e) != 0)
        name += e;
    return name;
}

// MRS (FUN_00413fd0, docs/mrs_footer.md): 12 B header, 768 B palette
// (special + 246 triples + 27 B discarded), a token machine for
// literal/solid-run/vertical-copy until width*height is filled, optional FX footer
// at the end. The 'CD'/'DO' tag is not validated by the runtime; only
// byte [3] ∈ {0,4} is.
ResourceResult<MrsImage> decodeMrs(const std::string& name,
                                   const std::vector<uint8_t>& d) {
    if (d.size() > kMaxMemberBytes)
        return fail<MrsImage>(ResourceErrorKind::Corrupt,
                              name + ": member above the allocation limit");
    if (d.size() < 12 + 768)
        return fail<MrsImage>(ResourceErrorKind::Truncated,
                              name + ": MRS smaller than header+palette");
    if (d[3] != 0 && d[3] != 4)
        return fail<MrsImage>(ResourceErrorKind::Corrupt,
                              name + ": invalid MRS header byte [3]");
    MrsImage img;
    img.name = name;
    img.width = le16(d, 4);
    img.height = le16(d, 6);
    img.originX = le16(d, 8);
    img.originY = le16(d, 10);
    img.memberBytes = d.size();
    if (img.width == 0 || img.height == 0 || img.width > kMaxDimension ||
        img.height > kMaxDimension ||
        size_t(img.width) * img.height > kMaxPixels)
        return fail<MrsImage>(ResourceErrorKind::Corrupt,
                              name + ": MRS dimensions out of bounds");
    // Palette: special + 246 triples; B+gbr mapping pinned down live.
    img.special = {d[12], d[13], d[14]};
    auto display = [](const uint8_t* t) {
        return std::array<uint8_t, 4>{t[1], t[2], t[0], 255};
    };
    img.palette[0] = display(img.special.data());
    img.palette[0][3] = 0; // index 0 = transparent (mode!=0: 0 -> 0xF7)
    for (int v = 1; v < 256; ++v) {
        const int idx = std::min(v - 1, 245);
        img.palette[v] = display(&d[15 + 3 * idx]);
    }
    const size_t total = size_t(img.width) * img.height;
    img.pixels.assign(total, 0);
    size_t pos = 12 + 768, done = 0;
    while (done < total) {
        if (pos >= d.size())
            return fail<MrsImage>(ResourceErrorKind::Truncated,
                                  name + ": MRS tokens ran out before the bitmap");
        const uint8_t flag = d[pos++];
        size_t count = 0;
        if ((flag & 0xC0) == 0) { // literal
            count = flag & 0x3F;
            if (count == 0) {
                if (pos >= d.size())
                    return fail<MrsImage>(ResourceErrorKind::Truncated,
                                          name + ": MRS literal without an extension");
                count = size_t(d[pos++]) + 0x40;
            }
            if (done + count > total)
                return fail<MrsImage>(ResourceErrorKind::Corrupt,
                                      name + ": MRS token goes past the bitmap");
            if (pos + count > d.size())
                return fail<MrsImage>(ResourceErrorKind::Truncated,
                                      name + ": truncated MRS literal");
            std::copy(d.begin() + pos, d.begin() + pos + count,
                      img.pixels.begin() + done);
            pos += count;
        } else if ((flag & 0x80) == 0) { // solid run: repeats the previous pixel
            count = flag & 0x3F;
            if (count == 0) {
                if (pos >= d.size())
                    return fail<MrsImage>(ResourceErrorKind::Truncated,
                                          name + ": MRS run without an extension");
                count = size_t(d[pos++]) + 0x40;
            }
            count += 1;
            if (done + count > total)
                return fail<MrsImage>(ResourceErrorKind::Corrupt,
                                      name + ": MRS token goes past the bitmap");
            const uint8_t color = done > 0 ? img.pixels[done - 1] : 0;
            std::fill(img.pixels.begin() + done,
                      img.pixels.begin() + done + count, color);
        } else { // vertical copy (LZ over the bitmap itself)
            if (pos >= d.size())
                return fail<MrsImage>(ResourceErrorKind::Truncated,
                                      name + ": truncated MRS copy");
            const size_t off = size_t(d[pos++]) | (size_t(flag & 0x0F) << 8);
            const int mid = (flag >> 4) & 7;
            if (mid == 0) {
                if (pos >= d.size())
                    return fail<MrsImage>(ResourceErrorKind::Truncated,
                                          name + ": MRS copy without an extension");
                count = size_t(d[pos++]) + 10;
            } else {
                count = size_t(mid) + 2;
            }
            if (done + count > total)
                return fail<MrsImage>(ResourceErrorKind::Corrupt,
                                      name + ": MRS token goes past the bitmap");
            if (done == 0 || off >= done)
                return fail<MrsImage>(ResourceErrorKind::Corrupt,
                                      name + ": MRS copy with source outside the bitmap");
            for (size_t i = 0; i < count; ++i)
                img.pixels[done + i] = img.pixels[done + i - 1 - off];
        }
        done += count;
    }
    img.consumedBytes = pos;
    std::set<uint8_t> used(img.pixels.begin(), img.pixels.end());
    img.colorsUsed = used.size();
    img.transparentPixels =
        size_t(std::count(img.pixels.begin(), img.pixels.end(), uint8_t(0)));
    // FX footer: count in the last byte, 128 B records going backwards.
    // a count outside 1..8 is image data, not a footer (docs/mrs_footer.md).
    if (!d.empty()) {
        const size_t count = d.back();
        if (count >= 1 && count <= 8 && d.size() >= 1 + 128 * count &&
            pos <= d.size() - 1 - 128 * count + 1) {
            const size_t base = d.size() - 1 - 128 * count;
            for (size_t i = 0; i < count; ++i) {
                const size_t rec = base + 128 * i;
                MrsFxRecord fx;
                fx.enabled = d[rec];
                fx.stepLimit = d[rec + 1];
                fx.stepIndex = d[rec + 2];
                fx.stepDelay = d[rec + 3];
                fx.desc4 = d[rec + 4];
                fx.intersect = d[rec + 5];
                fx.x = be16(d, rec + 0x0c);
                fx.y = be16(d, rec + 0x0e);
                fx.wUnits = be16(d, rec + 0x10);
                fx.h = be16(d, rec + 0x12);
                for (int k = 0; k < 16; ++k) {
                    fx.lut[k] = be16(d, rec + 0x14 + 3 * k);
                    fx.lutByte[k] = d[rec + 0x14 + 3 * k + 2];
                }
                img.fx.push_back(fx);
            }
        }
    }
    return succeed(std::move(img));
}

ResourceResult<MidiInfo> decodeMidi(const std::string& name,
                                    const std::vector<uint8_t>& d) {
    if (d.size() > kMaxMemberBytes)
        return fail<MidiInfo>(ResourceErrorKind::Corrupt,
                              name + ": member above the allocation limit");
    if (d.size() < 14)
        return fail<MidiInfo>(ResourceErrorKind::Truncated,
                              name + ": MIDI smaller than the SMF header");
    if (std::string(d.begin(), d.begin() + 4) != "MThd" || be32(d, 4) != 6)
        return fail<MidiInfo>(ResourceErrorKind::Corrupt,
                              name + ": invalid MThd header");
    MidiInfo info;
    info.name = name;
    info.format = be16(d, 8);
    info.tracks = be16(d, 10);
    info.division = be16(d, 12);
    info.memberBytes = d.size();
    if (info.format > 2 || info.tracks == 0 || info.division == 0)
        return fail<MidiInfo>(ResourceErrorKind::Corrupt,
                              name + ": SMF fields out of the expected range");
    size_t pos = 14, seen = 0;
    while (pos < d.size()) {
        if (pos + 8 > d.size())
            return fail<MidiInfo>(ResourceErrorKind::Truncated,
                                  name + ": truncated MIDI chunk");
        const std::string id(d.begin() + pos, d.begin() + pos + 4);
        const size_t chunk = be32(d, pos + 4);
        if (pos + 8 + chunk > d.size())
            return fail<MidiInfo>(ResourceErrorKind::Truncated,
                                  name + ": MIDI chunk goes past the member");
        if (id == "MTrk") ++seen;
        pos += 8 + chunk;
    }
    if (seen == 0)
        return fail<MidiInfo>(ResourceErrorKind::Corrupt,
                              name + ": no MTrk chunk");
    info.chunkTracks = uint16_t(seen);
    info.bytes = d;
    return succeed(std::move(info));
}

ResourceResult<WavInfo> decodeWav(const std::string& name,
                                  const std::vector<uint8_t>& d) {
    if (d.size() > kMaxMemberBytes)
        return fail<WavInfo>(ResourceErrorKind::Corrupt,
                             name + ": member above the allocation limit");
    if (d.size() < 44)
        return fail<WavInfo>(ResourceErrorKind::Truncated,
                             name + ": WAV smaller than the RIFF header");
    if (std::string(d.begin(), d.begin() + 4) != "RIFF" ||
        std::string(d.begin() + 8, d.begin() + 12) != "WAVE")
        return fail<WavInfo>(ResourceErrorKind::Corrupt,
                             name + ": invalid RIFF/WAVE header");
    WavInfo info;
    info.name = name;
    bool haveFmt = false, haveData = false;
    size_t pos = 12;
    while (pos + 8 <= d.size()) {
        const std::string id(d.begin() + pos, d.begin() + pos + 4);
        const size_t chunk = le32(d, pos + 4);
        if (pos + 8 + chunk > d.size())
            return fail<WavInfo>(ResourceErrorKind::Truncated,
                                 name + ": WAV chunk goes past the member");
        if (id == "fmt ") {
            if (chunk < 16)
                return fail<WavInfo>(ResourceErrorKind::Corrupt,
                                     name + ": fmt chunk too short");
            info.audioFormat = le16(d, pos + 8);
            info.channels = le16(d, pos + 10);
            info.sampleRate = le32(d, pos + 12);
            info.byteRate = le32(d, pos + 16);
            info.bitsPerSample = le16(d, pos + 22);
            haveFmt = true;
        } else if (id == "data") {
            info.dataBytes = chunk;
            haveData = true;
        }
        pos += 8 + chunk + (chunk & 1);
    }
    if (!haveFmt || !haveData)
        return fail<WavInfo>(ResourceErrorKind::Corrupt,
                             name + ": WAV without fmt/data chunks");
    if (info.audioFormat != 1 || info.channels == 0 || info.sampleRate == 0 ||
        info.bitsPerSample == 0)
        return fail<WavInfo>(ResourceErrorKind::Unsupported,
                             name + ": non-PCM WAV or zeroed fields");
    if (info.byteRate > 0)
        info.durationSeconds = double(info.dataBytes) / info.byteRate;
    info.bytes = d;
    return succeed(std::move(info));
}

ResourceResult<PageInfo> decodePage(const std::string& name,
                                    const std::vector<uint8_t>& d) {
    if (d.size() > kMaxMemberBytes)
        return fail<PageInfo>(ResourceErrorKind::Corrupt,
                              name + ": member above the allocation limit");
    PageInfo info;
    info.name = name;
    info.bytes = d;
    if (d.size() >= 2 && be16(d, 0) == 0x9597) {
        info.isNameTable = true;
        std::string label;
        for (size_t i = 2; i < d.size(); ++i) {
            if (d[i] == 0) {
                if (!label.empty()) { info.labels.push_back(label); label.clear(); }
            } else {
                const uint8_t c = d[i] == 0x80
                    ? uint8_t(0x20)
                    : uint8_t((d[i] >> 2) | (d[i] << 6));
                label.push_back(char(c));
            }
        }
        if (!label.empty()) info.labels.push_back(label);
    }
    return succeed(std::move(info));
}

ResourceService::ResourceService(Archives archives)
    : archives_(std::move(archives)) {}

std::string ResourceService::archiveFor(ResourceKind kind) const {
    switch (kind) {
        case ResourceKind::Mrs: return archives_.mrs;
        case ResourceKind::Midi: return archives_.midi;
        case ResourceKind::Wav: return archives_.eff;
        case ResourceKind::Page: return archives_.page;
    }
    return "";
}

static const char* extensionFor(ResourceKind kind) {
    switch (kind) {
        case ResourceKind::Mrs: return ".MRS";
        case ResourceKind::Midi: return ".MID";
        case ResourceKind::Wav: return ".WAV";
        case ResourceKind::Page: return ".DAT";
    }
    return "";
}

ResourceResult<std::vector<ResourceCatalogEntry>>
ResourceService::catalog() const {
    std::vector<ResourceCatalogEntry> out;
    for (ResourceKind kind : {ResourceKind::Mrs, ResourceKind::Midi,
                              ResourceKind::Wav, ResourceKind::Page}) {
        const std::string path = archiveFor(kind);
        if (path.empty()) continue;
        try {
            for (const auto& m : archiveData(path)->members)
                out.push_back({kind, m.name, path, m.begin, m.end - m.begin});
        } catch (const std::exception& e) {
            return fail<std::vector<ResourceCatalogEntry>>(
                ResourceErrorKind::Corrupt,
                path + ": " + e.what());
        }
    }
    return succeed(std::move(out));
}

ResourceResult<std::vector<uint8_t>> ResourceService::readMember(
        ResourceKind kind, const std::string& name,
        std::string& resolvedName) {
    const std::string path = archiveFor(kind);
    resolvedName = withExtension(name, extensionFor(kind));
    if (path.empty())
        return fail<std::vector<uint8_t>>(
            ResourceErrorKind::NotFound,
            resolvedName + ": archive of an unconfigured type");
    try {
        // Resolve case/extension against the real TOC before reading.
        const auto archive = archiveData(path);
        for (const auto& m : archive->members) {
            if (upper(m.name) == resolvedName) {
                if (m.end - m.begin > kMaxMemberBytes)
                    return fail<std::vector<uint8_t>>(
                        ResourceErrorKind::Corrupt,
                        m.name + ": member above the allocation limit");
                resolvedName = m.name;
                return succeed(std::vector<uint8_t>(
                    archive->bytes.begin() + m.begin,
                    archive->bytes.begin() + m.end));
            }
        }
    } catch (const std::exception& e) {
        return fail<std::vector<uint8_t>>(ResourceErrorKind::Io,
                                          path + ": " + e.what());
    }
    return fail<std::vector<uint8_t>>(ResourceErrorKind::NotFound,
                                      resolvedName + " is not in " + path);
}

template <typename T, typename Decode>
ResourceResult<std::shared_ptr<const T>> ResourceService::loadCached(
        ResourceKind kind, const std::string& name, Decode decode) {
    const std::string key = std::to_string(int(kind)) + ":" +
        withExtension(name, extensionFor(kind));
    auto it = cache_.find(key);
    if (it != cache_.end()) {
        ++hits_;
        return succeed(std::static_pointer_cast<const T>(it->second));
    }
    ++misses_;
    std::string resolved;
    auto bytes = readMember(kind, name, resolved);
    if (!bytes.ok())
        return fail<std::shared_ptr<const T>>(bytes.error->kind,
                                              bytes.error->message);
    auto decoded = decode(resolved, *bytes.value);
    if (!decoded.ok())
        return fail<std::shared_ptr<const T>>(decoded.error->kind,
                                              decoded.error->message);
    auto shared = std::make_shared<const T>(std::move(*decoded.value));
    cache_[key] = shared;
    return succeed(shared);
}

ResourceResult<std::shared_ptr<const MrsImage>>
ResourceService::loadMrs(const std::string& name) {
    return loadCached<MrsImage>(ResourceKind::Mrs, name, decodeMrs);
}
ResourceResult<std::shared_ptr<const MidiInfo>>
ResourceService::loadMidi(const std::string& name) {
    return loadCached<MidiInfo>(ResourceKind::Midi, name, decodeMidi);
}
ResourceResult<std::shared_ptr<const WavInfo>>
ResourceService::loadWav(const std::string& name) {
    return loadCached<WavInfo>(ResourceKind::Wav, name, decodeWav);
}
ResourceResult<std::shared_ptr<const PageInfo>>
ResourceService::loadPage(const std::string& name) {
    return loadCached<PageInfo>(ResourceKind::Page, name, decodePage);
}

void ResourceService::invalidate(ResourceKind kind, const std::string& name) {
    cache_.erase(std::to_string(int(kind)) + ":" +
                 withExtension(name, extensionFor(kind)));
}
void ResourceService::invalidateAll() {
    cache_.clear();
    archiveCache_.clear();
}

std::shared_ptr<const ArchiveData>
ResourceService::archiveData(const std::string& path) const {
    auto it = archiveCache_.find(path);
    if (it != archiveCache_.end()) return it->second;
    auto data = std::make_shared<const ArchiveData>(loadArchive(path));
    archiveCache_[path] = data;
    return data;
}
