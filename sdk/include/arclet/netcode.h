#pragma once
#include <stdint.h>

namespace arc {
// Fixed-point world coordinates. alpha is in [0,256].
struct NetTransform {
  int16_t x,y,angle;
  static NetTransform lerp(NetTransform a,NetTransform b,unsigned alpha) {
    auto mix=[alpha](int v,int w){return int16_t(v+(w-v)*int(alpha>256?256:alpha)/256);};
    return {mix(a.x,b.x),mix(a.y,b.y),mix(a.angle,b.angle)};
  }
};
template<class T> struct NetVar {
  T value{};
  bool set(T next) {
    if (value==next) return false;
    value=next;
    return true;
  }
};

// One object per stream. Use fixed-width, padding-free state on both ends.
// Keep a Baseline per observer. Advance only after a reliable acknowledgement.
template<class State> struct NetObject {
  static_assert(__is_trivially_copyable(State) && sizeof(State)<=160,"state too large");
  struct Baseline {
    uint32_t seq=0;
    uint16_t id=0;
    uint8_t owner=255;
    State state{};
  };
  struct Frame {
    uint32_t seq,base;
    uint16_t id;
    uint8_t owner;
    uint8_t changed[(sizeof(State)+7)/8];
    uint8_t values[sizeof(State)];
  };
  Baseline current{};
  uint32_t visible=~0u;
  void spawn(uint16_t id,uint8_t seat,const State &initial) {
    current.id=id; current.owner=seat; current.state=initial;
  }
  void despawn() {current.id=0;}
  bool owns(unsigned seat) const {return current.id && seat<32 && seat==current.owner;}
  Baseline snapshot(unsigned seat,uint32_t seq) const {
    Baseline next{};
    if (current.id && seat<32 && (visible&(1u<<seat))) next=current;
    next.seq=seq;
    return next;
  }
  static unsigned encode(Frame &f,const Baseline &ack,const Baseline &next,bool full=false) {
    f={}; f.seq=next.seq; f.id=next.id; f.owner=next.owner;
    if (!full && next.id && ack.id==next.id) f.base=ack.seq;
    const auto *a=(const uint8_t *)&ack.state,*b=(const uint8_t *)&next.state;
    unsigned n=0;
    if (next.id) for(unsigned i=0;i<sizeof(State);++i) if (!f.base || a[i]!=b[i]) {
      f.changed[i/8]|=1u<<(i%8);
      f.values[n++]=b[i];
    }
    return __builtin_offsetof(Frame,values)+n;
  }
  static bool apply(Baseline &local,const Frame &f,unsigned bytes) {
    unsigned n=__builtin_offsetof(Frame,values);
    if(bytes<n || !f.seq || int32_t(f.seq-local.seq)<=0 ||
       (f.base && (f.base!=local.seq || local.id!=f.id))) return false;
    Baseline next=f.base?local:Baseline{};
    next.seq=f.seq; next.id=f.id; next.owner=f.owner;
    auto *p=(uint8_t *)&next.state;
    unsigned k=0;
    if (f.id) for(unsigned i=0;i<sizeof(State);++i) {
      if(f.changed[i/8]&(1u<<(i%8))) {
        if(n+k>=bytes) return false;
        p[i]=f.values[k++];
      } else if(!f.base) return false;
    }
    if(n+k!=bytes) return false;
    local=next;
    return true;
  }
};
}
