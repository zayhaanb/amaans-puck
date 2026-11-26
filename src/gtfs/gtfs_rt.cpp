#include "gtfs/gtfs_rt.h"

#include <cstring>

namespace gtfs {
namespace {

// Protobuf wire-format cursor over [p, end).
struct Reader {
  const uint8_t* p;
  const uint8_t* end;
  bool ok = true;

  bool more() const { return ok && p < end; }

  uint64_t varint() {
    uint64_t v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
      if (p >= end) { ok = false; return 0; }
      uint8_t b = *p++;
      v |= uint64_t(b & 0x7F) << shift;
      if (!(b & 0x80)) return v;
    }
    ok = false;
    return 0;
  }

  // Reads a tag; returns field number, sets wire type.
  uint32_t tag(int& wire) {
    uint64_t t = varint();
    wire = int(t & 7);
    return uint32_t(t >> 3);
  }

  Reader sub() {
    uint64_t n = varint();
    if (!ok || n > uint64_t(end - p)) { ok = false; return Reader{end, end, false}; }
    Reader r{p, p + n};
    p += n;
    return r;
  }

  void skip(int wire) {
    switch (wire) {
      case 0: varint(); break;
      case 1: if (end - p < 8) ok = false; else p += 8; break;
      case 2: sub(); break;
      case 5: if (end - p < 4) ok = false; else p += 4; break;
      default: ok = false;  // groups (3/4) are not used by GTFS-rt
    }
  }
};

void copyField(char* dst, size_t cap, Reader r) {
  size_t n = size_t(r.end - r.p);
  if (n >= cap) n = cap - 1;
  memcpy(dst, r.p, n);
  dst[n] = 0;
}

void baseRoute(char* r) {
  // 6X -> 6, 7X -> 7, FX -> F
  if ((r[0] == '6' || r[0] == '7' || r[0] == 'F') && r[1] == 'X' && r[2] == 0) r[1] = 0;
}

int64_t stopTimeEvent(Reader r) {
  int64_t t = 0;
  while (r.more()) {
    int w;
    uint32_t f = r.tag(w);
    if (f == 2 && w == 0) t = int64_t(r.varint());
    else r.skip(w);
  }
  return r.ok ? t : 0;
}

bool tripUpdate(Reader r, Feed& out, const StopFilter& keep) {
  char route[4] = {0};
  // stop_time_updates may precede trip in theory; collect then stamp route.
  size_t first = out.arrivals.size();
  while (r.more()) {
    int w;
    uint32_t f = r.tag(w);
    if (f == 1 && w == 2) {  // TripDescriptor
      Reader t = r.sub();
      while (t.more()) {
        int tw;
        uint32_t tf = t.tag(tw);
        if (tf == 5 && tw == 2) copyField(route, sizeof route, t.sub());
        else t.skip(tw);
      }
      if (!t.ok) return false;
    } else if (f == 2 && w == 2) {  // StopTimeUpdate
      Reader s = r.sub();
      Arrival a{};
      int64_t arr = 0, dep = 0;
      while (s.more()) {
        int sw;
        uint32_t sf = s.tag(sw);
        if (sf == 4 && sw == 2) copyField(a.stop, sizeof a.stop, s.sub());
        else if (sf == 2 && sw == 2) arr = stopTimeEvent(s.sub());
        else if (sf == 3 && sw == 2) dep = stopTimeEvent(s.sub());
        else s.skip(sw);
      }
      if (!s.ok) return false;
      a.time = arr ? arr : dep;
      if (a.time && a.stop[0] && (!keep || keep(a.stop))) out.arrivals.push_back(a);
    } else {
      r.skip(w);
    }
  }
  if (!r.ok) return false;
  baseRoute(route);
  for (size_t i = first; i < out.arrivals.size(); i++) memcpy(out.arrivals[i].route, route, sizeof route);
  return true;
}

}  // namespace

bool decodeFeed(const uint8_t* data, size_t len, Feed& out, const StopFilter& keep) {
  out = Feed{};
  Reader r{data, data + len};
  while (r.more()) {
    int w;
    uint32_t f = r.tag(w);
    if (f == 1 && w == 2) {  // FeedHeader
      Reader h = r.sub();
      while (h.more()) {
        int hw;
        uint32_t hf = h.tag(hw);
        if (hf == 3 && hw == 0) out.headerTime = int64_t(h.varint());
        else h.skip(hw);
      }
      if (!h.ok) return false;
    } else if (f == 2 && w == 2) {  // FeedEntity
      Reader e = r.sub();
      while (e.more()) {
        int ew;
        uint32_t ef = e.tag(ew);
        if (ef == 3 && ew == 2) {
          if (!tripUpdate(e.sub(), out, keep)) return false;
        } else {
          e.skip(ew);
        }
      }
      if (!e.ok) return false;
    } else {
      r.skip(w);
    }
  }
  return r.ok && out.headerTime > 0;
}

void shiftFeed(Feed& f, int64_t delta) {
  f.headerTime += delta;
  for (auto& a : f.arrivals) a.time += delta;
}

}  // namespace gtfs
