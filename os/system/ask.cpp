#include "system/ask.h"

#include <stdio.h>

namespace arc::ui {
namespace {

constexpr char kTitle[] = "Arclet ID";

// False = HOME.
bool settled(ArcIdAnswer &answer) {
  for (;;) {
    api().id_answer(&answer);
    if (answer.state != ARC_ID_WAITING) return true;
    system().core->next_frame();
    if (closing()) return false;
    working(kTitle, tr("Connecting...", "Зачекай..."), -1);
  }
}

// The reason goes on the screen, so that a photo of it is enough to find the cause.
const char *offline(int status) {
  static char line[64];
  const char *what = "HTTP";
  unsigned code = unsigned(status), hex = 0;
  if (status < 0) {
    code = 0;
    const unsigned why = unsigned(-status);
    if (why > 0x10000) what = "TLS", hex = why - 0x10000;
    else if (why == 0x8001) what = "DNS";
    else if (why == 0x8004 || why == 0x8006 || why == 0x8009) what = "timeout", hex = why;
    else if (why >= 0x100) what = "net", hex = why;
    else what = why == 1 ? "time" : why == 2 ? "NVS" : why == 3 ? "RAM" : why == 4 ? "no reply" : "bad reply";
  }
  const int n = snprintf(line, sizeof line, "%s\n%s", tr("Service offline", "Немає зв'язку"), what);
  if (hex) snprintf(line + n, sizeof line - n, " %x", hex);
  else if (code) snprintf(line + n, sizeof line - n, " %u", code);
  return line;
}

const char *reason(uint32_t op, const ArcIdAnswer &a) {
  const bool store = op == ARC_ID_PENDING || op == ARC_ID_ACCEPT || op == ARC_ID_REJECT;
  if (!a.status) {
    return state().wifi == ARC_WIFI_CONNECTED ? tr("Service offline", "Немає зв'язку")
                                              : tr("Connect to Wi-Fi first.", "Спершу підключись до Wi-Fi.");
  }
  if (op == ARC_ID_SOCIAL && (a.status == 401 || a.status == 409)) return tr("Action unavailable", "Дія недоступна");
  if (op == ARC_ID_LINKS && a.status == 401) return tr("Sign in to Arclet ID", "Увійди в Arclet ID");
  if (store && a.status == 401) return tr("Owner only", "Лише власник");
  if (op == ARC_ID_REGISTER && a.status == 409) return tr("Nick taken", "Нік зайнято");
  switch (a.status) {
    case 401: return tr("Check login or code", "Перевір дані або код");
    case 409: return tr("Player has another ID", "Гравець має інший ID");
    case 429: return tr("Try in one minute", "Спробуй за хвилину");
    case 507: return tr("Session write failed", "Помилка запису");
  }
  return offline(a.status);
}

}  // namespace

bool ask(const ArcIdRequest &request, ArcIdAnswer &answer) {
  if (!settled(answer)) return false;  // a question sent without waiting for its answer
  const bool asked = api().id_request(&request) != 0;
  if (asked && !settled(answer)) return false;
  if (!asked) answer = {};
  if (closing()) return false;
  if (answer.status == 200) return true;
  if (answer.status == 409 && *answer.code) return false;
  notice(kTitle, reason(request.op, answer));
  return false;
}

bool signedIn(const char *title) {
  ArcIdAnswer answer;
  api().id_answer(&answer);
  if (answer.linked) return true;
  const char *buttons[] = {tr("Sign in", "Увійти"), tr("Back", "Назад")};
  if (dialog(title, tr("Sign in with Arclet ID first.", "Спершу увійди через Arclet ID."), buttons, 2) == 0)
    api().launch_with("arclet-id", "");
  return false;
}

}  // namespace arc::ui
