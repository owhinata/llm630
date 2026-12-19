#include "mp4.h"

#include <cstdio>
#include <initializer_list>
#include <stdexcept>

namespace {

std::string Number(uint64_t value, int bytes) {
  std::string out;
  while (bytes--) out += static_cast<char>(value >> (8 * bytes) & 0xff);
  return out;
}
std::string U16(uint32_t value) { return Number(value, 2); }
std::string U32(uint32_t value) { return Number(value, 4); }
std::string Zeros(int count) { return std::string(count, '\0'); }

std::string Box(const char* type, std::initializer_list<std::string> parts) {
  std::string body;
  for (const std::string& p : parts) body += p;
  return U32(8 + body.size()) + type + body;
}

// No rotation, no scaling.
std::string Matrix() {
  return U32(0x10000) + Zeros(12) + U32(0x10000) + Zeros(12) + U32(0x40000000);
}

}  // namespace

H264Picture::H264Picture(const uint8_t* data, size_t size) {
  const auto is_start = [data, size](size_t i) {
    return i + 3 <= size && !data[i] && !data[i + 1] && data[i + 2] == 1;
  };
  size_t i = 0;
  while (i < size && !is_start(i)) ++i;
  while (i < size) {
    const size_t begin = i + 3;
    for (i = begin; i < size && !is_start(i);) ++i;
    size_t end = i;
    while (end > begin && !data[end - 1]) --end;
    if (end == begin) continue;
    const std::string unit(data + begin, data + end);
    const int type = unit[0] & 0x1f;
    if (type == 7) {
      sps = unit;
    } else if (type == 8) {
      pps = unit;
    } else if (type == 1 || type == 5) {
      key |= type == 5;
      slices += U32(unit.size()) + unit;
    }
  }
}

std::string CodecName(const std::string& sps) {
  if (sps.size() < 4) throw std::runtime_error("bad H.264 settings");
  char name[16];
  snprintf(name, sizeof(name), "avc1.%02x%02x%02x", sps[1] & 0xff,
           sps[2] & 0xff, sps[3] & 0xff);
  return name;
}

std::string Mp4Header(const std::string& sps, const std::string& pps, int width,
                      int height) {
  const std::string avcc =
      Box("avcC", {Number(1, 1), sps.substr(1, 3), "\xff\xe1", U16(sps.size()),
                   sps, Number(1, 1), U16(pps.size()), pps,
                   // High profile: 4:2:0, 8 bits
                   "\xfd\xf8\xf8", Zeros(1)});
  const std::string avc1 =
      Box("avc1", {Zeros(6), U16(1), Zeros(16), U16(width), U16(height),
                   U32(0x480000), U32(0x480000), Zeros(4), U16(1), Zeros(32),
                   U16(24), U16(0xffff), avcc});
  const std::string samples =
      Box("stbl", {Box("stsd", {Zeros(4), U32(1), avc1}),
                   Box("stts", {Zeros(8)}), Box("stsc", {Zeros(8)}),
                   Box("stsz", {Zeros(12)}), Box("stco", {Zeros(8)})});
  const std::string data =
      Box("dinf", {Box("dref", {Zeros(4), U32(1), Box("url ", {U32(1)})})});
  const std::string media = Box(
      "mdia", {Box("mdhd", {Zeros(12), U32(kMp4TicksPerSecond), Zeros(4),
                            U16(0x55c4), Zeros(2)}),  // no language
               Box("hdlr", {Zeros(8), "vide", Zeros(13)}),
               Box("minf", {Box("vmhd", {U32(1), Zeros(8)}), data, samples})});
  const std::string track =
      Box("trak", {Box("tkhd", {U32(3), Zeros(8), U32(1), Zeros(24), Matrix(),
                                U16(width), Zeros(2), U16(height), Zeros(2)}),
                   media});
  const std::string movie =
      Box("mvhd", {Zeros(12), U32(kMp4TicksPerSecond), Zeros(4), U32(0x10000),
                   U16(0x100), Zeros(10), Matrix(), Zeros(24), U32(2)});
  const std::string fragments =
      Box("mvex", {Box("trex", {Zeros(4), U32(1), U32(1), Zeros(12)})});
  return Box("ftyp", {"iso5", U32(0x200), "iso5", "iso6", "mp41"}) +
         Box("moov", {movie, track, fragments});
}

std::string Mp4Fragment(uint32_t number, uint64_t time, uint32_t duration,
                        const H264Picture& picture) {
  // Whether other pictures are needed to show this one.
  const uint32_t flags = picture.key ? 0x02000000 : 0x01010000;
  const auto build = [&](uint32_t offset) {
    return Box(
        "moof",
        {Box("mfhd", {Zeros(4), U32(number)}),
         Box("traf",
             {Box("tfhd", {U32(0x020000), U32(1)}),  // offsets from moof
              Box("tfdt", {U32(0x01000000), Number(time, 8)}),
              // Has the data's offset and the duration, size and flags.
              Box("trun", {U32(0x000701), U32(1), U32(offset), U32(duration),
                           U32(picture.slices.size()), U32(flags)})})});
  };
  return build(build(0).size() + 8) + Box("mdat", {picture.slices});
}
