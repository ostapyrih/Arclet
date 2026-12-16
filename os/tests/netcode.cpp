#include <arclet/netcode.h>
#include <cassert>
#include <cstdio>
int main() {
  using Object=arc::NetObject<arc::NetTransform>;
  Object obj;
  Object::Baseline local{},late{};
  Object::Frame f;
  obj.spawn(42,1,{5,6,0});
  assert(obj.owns(1)&&!obj.owns(0));
  auto full=obj.encode(f,{},obj.snapshot(1,1));
  assert(obj.apply(local,f,full));
  obj.current.state.x=15;
  auto delta=obj.encode(f,local,obj.snapshot(1,2));
  assert(delta<full && !obj.apply(late,f,delta) && !obj.apply(local,f,delta-1));
  assert(obj.apply(local,f,delta) && !obj.apply(local,f,delta));
  assert(arc::NetTransform::lerp({5,6,0},local.state,128).x==10);
  obj.visible=2;
  auto n=obj.encode(f,{},obj.snapshot(1,3));
  assert(obj.apply(late,f,n) && late.state.x==15);
  n=obj.encode(f,late,obj.snapshot(0,4));
  assert(obj.apply(late,f,n) && !late.id);
  obj.despawn();
  n=obj.encode(f,local,obj.snapshot(1,5));
  assert(obj.apply(local,f,n)&&!local.id);
  printf("Object %zu bytes, baseline %zu, full %u, delta %u\n",sizeof(obj),sizeof(local),full,delta);
}
