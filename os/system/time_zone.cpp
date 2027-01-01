// The screen that chooses a time zone.
#include <stdio.h>

#include "system/ui.h"
#include "system/zones.h"

namespace arc::ui {
namespace {

using namespace arclet::zones;

const struct Place { int zone; const char *en, *uk; } kPlaces[] = {
    {make(kNone, -600), "Honolulu", "Гонолулу"},
    {make(kAmerica, -540), "Anchorage", "Анкоридж"},
    {make(kAmerica, -480), "Los Angeles", "Лос-Анджелес"},
    {make(kAmerica, -420), "Denver", "Денвер"},
    {make(kNone, -420), "Phoenix", "Фінікс"},
    {make(kAmerica, -360), "Chicago", "Чикаго"},
    {make(kNone, -360), "Mexico City", "Мехіко"},
    {make(kAmerica, -300), "New York", "Нью-Йорк"},
    {make(kNone, -300), "Bogota, Lima", "Богота, Ліма"},
    {make(kAmerica, -240), "Halifax", "Галіфакс"},
    {make(kAmerica, -210), "St. John's", "Сент-Джонс"},
    {make(kNone, -180), "Sao Paulo", "Сан-Паулу"},
    {kUtc, "UTC, Reykjavik", "UTC, Рейк’явік"},
    {make(kEurope, 0), "London, Lisbon", "Лондон, Лісабон"},
    {make(kEurope, 60), "Warsaw, Berlin", "Варшава, Берлін"},
    {make(kNone, 60), "Lagos", "Лагос"},
    {kKyiv, "Kyiv, Helsinki", "Київ, Гельсінкі"},
    {make(kNone, 120), "Johannesburg", "Йоганнесбург"},
    {make(kNone, 180), "Istanbul", "Стамбул"},
    {make(kNone, 210), "Tehran", "Тегеран"},
    {make(kNone, 240), "Dubai, Tbilisi", "Дубай, Тбілісі"},
    {make(kNone, 300), "Tashkent", "Ташкент"},
    {make(kNone, 330), "Delhi", "Делі"},
    {make(kNone, 345), "Kathmandu", "Катманду"},
    {make(kNone, 360), "Dhaka", "Дакка"},
    {make(kNone, 420), "Bangkok", "Бангкок"},
    {make(kNone, 480), "Singapore", "Сінгапур"},
    {make(kNone, 540), "Tokyo, Seoul", "Токіо, Сеул"},
    {make(kNone, 570), "Darwin", "Дарвін"},
    {make(kNone, 600), "Brisbane", "Брисбен"},
    {make(kAustralia, 570), "Adelaide", "Аделаїда"},
    {make(kAustralia, 600), "Sydney", "Сідней"},
    {make(kNewZealand, 720), "Auckland", "Окленд"},
};
constexpr int kCount = sizeof kPlaces / sizeof *kPlaces;

}  // namespace

const char *zoneName(int zone) {
  for (const Place &p : kPlaces)
    if (p.zone == zone) return tr(p.en, p.uk);
  return "UTC";
}

bool timeZone() {
  ArcSettings now{};
  api().settings(&now);
  int sel = 0;
  for (int i = 0; i < kCount; i++)
    if (kPlaces[i].zone == now.zone) sel = i;
  const int i = list({tr("Time zone", "Часовий пояс"), nullptr, [](void *) { return kCount; },
                      [](void *, int row, Row &r) {
                        const int at = offset(kPlaces[row].zone), away = at < 0 ? -at : at;
                        r.label = tr(kPlaces[row].en, kPlaces[row].uk);
                        snprintf(r.text, sizeof r.text, away % 60 ? "%s%d:%02d" : "%s%d", at < 0 ? "-" : "+", away / 60,
                                 away % 60);
                        r.value = r.text;
                      }}, sel);
  if (i == kBack) return false;
  api().set_setting(ARC_SET_ZONE, kPlaces[i].zone);
  return true;
}

}  // namespace arc::ui
