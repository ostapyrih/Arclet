// The display scans out the most recent complete RGB565 buffer at 60 Hz, even
// when the guest draws less often. Frame acquisition never blocks SDL events.
#include <SDL.h>
#include <SDL_test_font.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

using Clock = std::chrono::steady_clock;

static void sendByte(unsigned char byte) { (void)write(STDOUT_FILENO, &byte, 1); }

static int keyboard(SDL_Keycode key, const char *enabled) {
  switch (key) {
    case SDLK_UP: return 'U';
    case SDLK_DOWN: return 'D';
    case SDLK_LEFT: return 'L';
    case SDLK_RIGHT: return 'R';
    case SDLK_RETURN: return 'A';
    case SDLK_ESCAPE: return 'B';
    case SDLK_HOME: case SDLK_q: return 'q';
  }
  if (key >= 'a' && key <= 'z') key -= 'a' - 'A';
  if (key <= 0 || key > 127) return -1;
  if (strchr("UDLRAB", key)) return key;
  const char *extended = "XY12345678FHTGJ;IK";
  const char *match = strchr(extended, key);
  return match && strchr(enabled, key) ? 0x86 + int(match - extended) : -1;
}

static int audio() {
  if (SDL_Init(SDL_INIT_AUDIO) < 0) {
    fprintf(stderr, "[audio] %s\n", SDL_GetError());
    return 1;
  }
  SDL_AudioSpec format{};
  format.freq = 22050;
  format.format = AUDIO_S16LSB;
  format.channels = 1;
  format.samples = 512;
  auto device = SDL_OpenAudioDevice(nullptr, 0, &format, nullptr, 0);
  if (!device) {
    fprintf(stderr, "[audio] %s\n", SDL_GetError());
    SDL_Quit();
    return 1;
  }
  uint8_t pcm[512];
  bool playing = false;
  int result = 0;
  while (fread(pcm, sizeof pcm, 1, stdin) == 1) {
    // Bound latency when QEMU or host playback catches up after scheduling stalls.
    if (SDL_GetQueuedAudioSize(device) > 4096) SDL_ClearQueuedAudio(device);
    if (SDL_QueueAudio(device, pcm, sizeof pcm) < 0) {
      fprintf(stderr, "[audio] %s\n", SDL_GetError());
      result = 1;
      break;
    }
    if (!playing && SDL_GetQueuedAudioSize(device) >= 2048) {
      SDL_PauseAudioDevice(device, 0);
      playing = true;
    }
  }
  SDL_CloseAudioDevice(device);
  SDL_Quit();
  return result;
}

int main(int argc, char **argv) {
  if (argc == 2 && !strcmp(argv[1], "--audio")) return audio();
  if (argc != 5) return 1;
  const int w = atoi(argv[2]), h = atoi(argv[3]), scale = w >= 320 ? 2 : 4;
  const char *enabled = "";
  if (!strcmp(argv[1], "h1")) enabled = "XY12345678FHTGJ;IK";
  if (!strcmp(argv[1], "kodeck-v05")) enabled = "XY12FHTG";
  const int width = w * scale, screenHeight = h * scale, bar = 40;
  const std::string title = std::string("Arclet OS — ") + argv[1];
  if (SDL_Init(SDL_INIT_VIDEO) < 0) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
  auto *window = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                  width, screenHeight + bar, SDL_WINDOW_SHOWN);
  auto *renderer = window ? SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED) : nullptr;
  if (!renderer && window) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
  auto *texture = renderer ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, w, h) : nullptr;
  if (!texture) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
  const int fd = open(argv[4], O_RDWR);
  if (fd < 0) { perror("display FIFO"); return 1; }
  std::vector<uint16_t> latest(w*h);
  std::mutex lock;
  std::atomic<bool> running{true};
  constexpr auto interval = std::chrono::nanoseconds(16666667);
  unsigned received = 0, changed = 0, uploaded = 0;
  std::thread reader([&] {
    std::vector<uint16_t> next(w*h);
    const size_t bytes = next.size() * sizeof(uint16_t);
    auto deadline = Clock::now();
    while (running) {
      sendByte(0);
      size_t offset = 0;
      while (running && offset < bytes) {
        const auto n = read(fd, reinterpret_cast<char *>(next.data()) + offset, bytes - offset);
        if (n > 0) offset += size_t(n);
      }
      if (!running) break;
      {
        std::lock_guard<std::mutex> guard(lock);
        if (next != latest) { next.swap(latest); ++changed; }
        ++received;
      }
      deadline += interval;
      if (deadline < Clock::now() - interval) deadline = Clock::now();
      std::this_thread::sleep_until(deadline);
    }
  });
  const char keys[] = "UDLRABq";
  const char *labels[] = {"Up", "Down", "Left", "Right", "A", "B", "HOME"};
  SDL_Rect screen{0, 0, width, screenHeight};
  // The controls never change; rasterize them once rather than submitting
  // every button and glyph alongside each guest frame.
  auto *controls = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, width, bar);
  if (!controls || SDL_SetRenderTarget(renderer, controls) < 0) {
    fprintf(stderr, "Could not draw panel controls: %s\n", SDL_GetError());
    running = false;
    (void)write(fd, "", 1);
    reader.join();
    return 1;
  }
  SDL_SetRenderDrawColor(renderer, 24, 26, 30, 255);
  SDL_RenderClear(renderer);
  SDL_SetRenderDrawColor(renderer, 210, 215, 222, 255);
  for (int i = 0; i < 7; i++) {
    SDL_Rect button{i*width/7+2, 3, width/7-4, bar-6};
    SDL_RenderDrawRect(renderer, &button);
    SDLTest_DrawString(renderer, button.x+(button.w-int(strlen(labels[i]))*8)/2, 16, labels[i]);
  }
  SDL_SetRenderTarget(renderer, nullptr);
  SDL_Rect strip{0, screenHeight, width, bar};
  {
    std::lock_guard<std::mutex> guard(lock);
    SDL_UpdateTexture(texture, nullptr, latest.data(), w*2);
  }
  auto start = Clock::now(), deadline = start;
  unsigned presents = 0;
  bool reported = false;
  while (running) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
      int key = -1;
      if (event.type == SDL_QUIT) running = false;
      if (event.type == SDL_KEYDOWN) key = keyboard(event.key.keysym.sym, enabled);
      if (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_LEFT &&
          event.button.y >= screenHeight && event.button.x >= 0 && event.button.x < width)
        key = keys[event.button.x * 7 / width];
      if (key >= 0) sendByte(key);
    }
    {
      std::lock_guard<std::mutex> guard(lock);
      if (uploaded != changed) { SDL_UpdateTexture(texture, nullptr, latest.data(), w*2); uploaded = changed; }
    }
    SDL_SetRenderDrawColor(renderer, 24, 26, 30, 255);
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, texture, nullptr, &screen);
    SDL_RenderCopy(renderer, controls, nullptr, &strip);
    SDL_RenderPresent(renderer);
    ++presents;
    auto now = Clock::now();
    double elapsed = std::chrono::duration<double>(now-start).count();
    if (!reported && elapsed >= 5.0) {
      std::lock_guard<std::mutex> guard(lock);
      fprintf(stderr, "[display] %.1f presents/s, %.1f framebuffer reads/s, %.1f changed images/s\n",
              presents/elapsed, received/elapsed, changed/elapsed);
      reported = true;
    }
    deadline += interval;
    if (deadline < now - std::chrono::milliseconds(17)) deadline = now;
    std::this_thread::sleep_until(deadline);
  }
  // Wake a reader waiting for the next guest frame when the window closes.
  const int wake = open(argv[4], O_WRONLY | O_NONBLOCK);
  if (wake >= 0) { (void)write(wake, "", 1); close(wake); }
  reader.join();
  close(fd);
  SDLTest_CleanupTextDrawing();
  SDL_DestroyTexture(controls);
  SDL_DestroyTexture(texture);
  SDL_DestroyRenderer(renderer);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
