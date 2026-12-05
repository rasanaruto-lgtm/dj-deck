#include "App.h"

#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/resource.h>
#endif

#include "Font.h"
#include "TextRenderer.h"
#include "Theme.h"
#include "View.h"
#include "analyze/AnalysisCache.h"
#include "analyze/BrickBpm.h"
#include "core/Engine.h"
#include "decode/AudioFile.h"
#include "sinks/SdlSink.h"

namespace dj {

namespace {
const AudioFormat kFormat{48000, 2};

// 3x3 deck blocks, with the fader spanning rows 0-1. Blocks:
//   0 HIGH  1 ---   2 VOL
//   3 MID   4 FILTER
//   5 LOW   6 F1    7 F2
// Direction order: up, down, left, right.
const int kNav[8][4] = {
    {-1, 3, -1, 1}, // 0 LOW
    {-1, 4,  0, 2}, // 1 MID
    {-1, 7,  1,-1}, // 2 VOL (tall)
    { 0, 5, -1, 4}, // 3 HIGH
    { 1, 6,  3, 2}, // 4 FILTER
    { 3,-1, -1, 6}, // 5 F0
    { 4,-1,  5, 7}, // 6 F1
    { 2,-1,  6,-1}, // 7 F2
};

int blockParam(int block) {
    switch (block) {
        case 0: return 3; // HIGH
        case 2: return 0; // VOL
        case 3: return 2; // MID
        case 4: return 4; // FILTER
        case 5: return 1; // LOW
        default: return -1;
    }
}

// The scratch pad occupies one of the three formerly-empty grid blocks
// (bottom-right). In control mode the stick flicks trigger scratches.
constexpr int kScratchBlock = 7;

// Deck A's empty block right of HIGH is the dub siren pad.
constexpr int kDubBlock = 1;

// Centre block: bipolar low-pass / high-pass filter with an L3/R3 latch.
constexpr int kFilterBlock = 4;
constexpr int kSlipBlock = 6;

// Bottom-middle block: slip roll. Hold L3/R3 and pick a length with the stick.

// Deck B's block right of HIGH is the jungle break pad (hold R3).
constexpr int kBreaksBlock = 1;

}

App::App() = default;

App::~App() {
    analyzeCancel_.store(true);
    if (analyzer_.joinable()) analyzer_.join();
    for (auto& t : loader_) if (t.joinable()) t.join();
    if (pad_) SDL_GameControllerClose(pad_);
    if (sink_) sink_->close();
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    SDL_Quit();
}

bool App::init() {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER |
                 SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }

    // Open the first game controller directly (muOS exposes the pad as a
    // GameController when SDL_GAMECONTROLLERCONFIG is set by the launcher).
    SDL_GameControllerEventState(SDL_ENABLE);
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (SDL_IsGameController(i)) {
            pad_ = SDL_GameControllerOpen(i);
            if (pad_) break;
        }
    }
    std::fprintf(stderr, "controller: %s\n",
                 pad_ ? SDL_GameControllerName(pad_) : "(none)");

    window_ = SDL_CreateWindow("DJ Deck", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               theme::W, theme::H, SDL_WINDOW_SHOWN);
    if (!window_) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return false;
    }

    renderer_ = SDL_CreateRenderer(window_, -1,
                                   SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer_) {
        renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!renderer_) {
        std::fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        return false;
    }

    engine_ = std::make_unique<Engine>(kFormat);
    sink_ = std::make_unique<SdlSink>();
    audioOk_ = sink_->open(kFormat, [this](float* out, int frames) {
        engine_->renderMaster(out, frames);
    });
    if (!audioOk_) {
        std::fprintf(stderr, "warning: audio device unavailable (%s); running silent\n",
                     SDL_GetError());
    }

    layout_ = computeLayout();

    text_ = std::make_unique<TextRenderer>();
    char* base = SDL_GetBasePath();
    std::string baseDir = base ? base : ".";
    SDL_free(base);
    text_->init(renderer_, baseDir + "assets/fonts/");
    if (!text_->ok()) {
        std::fprintf(stderr, "warning: DSEG fonts unavailable; using bitmap fallback\n");
    }

    musicDir_ = baseDir + "assets/music";
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        std::string cacheDir = "/mnt/mmc/djdeck_cache";
        if (!fs::is_directory("/mnt/mmc", ec))
            cacheDir = baseDir + "djdeck_cache";
        AnalysisCache::configure(cacheDir);
        std::fprintf(stderr, "analysis cache: %s\n", cacheDir.c_str());
    }
    loadBpmCache();
    engine_->loadBreaks(baseDir + "assets/breaks");
    refreshBrowser();

    return true;
}

int App::run(const std::vector<std::string>& args) {
    bool selftest = false;
    bool audiotest = false;
    bool bench = false;
    std::vector<std::string> files;
    for (const auto& a : args) {
        if (a == "--selftest") selftest = true;
        else if (a == "--audiotest") audiotest = true;
        else if (a == "--bench") bench = true;
        else if (a.rfind("--music=", 0) == 0) musicDir_ = a.substr(8);
        else if (!a.empty() && a[0] != '-') files.push_back(a);
    }
    if (!musicDir_.empty()) refreshBrowser();

    int loaded = 0;
    for (size_t i = 0; i < files.size() && i < 2; ++i) {
        if (engine_->loadTrack(static_cast<int>(i), files[i])) {
            ++loaded;
        } else {
            std::fprintf(stderr, "%s\n", engine_->lastError().c_str());
        }
    }

    // No tracks supplied (e.g. the muOS port): open the song browser.
    if (files.empty()) {
        refreshBrowser();
        browserOpen_ = true;
    }

    if (bench) {
        if (loaded == 0) {
            std::printf("bench: no tracks loaded\n");
            return 1;
        }
        // Let background analysis finish so it does not compete for CPU.
        for (int w = 0; w < 1200; ++w) {
            bool ready = true;
            for (int i = 0; i < loaded; ++i) {
                if (!engine_->deck(i).grid) { ready = false; break; }
            }
            if (ready) break;
            SDL_Delay(50);
        }
        engine_->setPlaying(0, true);
        if (loaded > 1) engine_->setPlaying(1, true);
        engine_->setCrossfader(0.5f);

        const Uint64 freq = SDL_GetPerformanceFrequency();
        auto runCase = [&](const char* name, double tempoA, double tempoB,
                           int frames) {
            engine_->setTempo(0, tempoA);
            if (loaded > 1) engine_->setTempo(1, tempoB);
            std::vector<float> buf(static_cast<size_t>(frames) * 2, 0.0f);
            // Warm up past the ~300 ms tempo glide.
            for (int k = 0; k < 400; ++k) engine_->renderMaster(buf.data(), frames);
            const int blocks = frames <= 256 ? 4000 : 2000;
            const Uint64 t0 = SDL_GetPerformanceCounter();
            for (int k = 0; k < blocks; ++k) engine_->renderMaster(buf.data(), frames);
            const Uint64 t1 = SDL_GetPerformanceCounter();
            const double sec = static_cast<double>(t1 - t0) /
                               static_cast<double>(freq);
            const double ms = sec * 1000.0 / blocks;
            const double budget = 1000.0 * frames / 48000.0;
            std::printf("bench %-12s frames=%d  %.3f ms/block  %.1f%% realtime\n",
                        name, frames, ms, ms / budget * 100.0);
        };

        runCase("direct", 1.0, 1.0, 512);
        runCase("stretch", 1.03, 0.97, 512);
        runCase("direct-256", 1.0, 1.0, 256);
        runCase("stretch-256", 1.03, 0.97, 256);
        return 0;
    }

    if (selftest) {
        // Analysis now runs in the background; wait for it before reporting.
        for (int w = 0; w < 1800 && loaded > 0; ++w) {
            bool ready = true;
            for (int i = 0; i < loaded; ++i) {
                if (!engine_->deck(i).grid) { ready = false; break; }
            }
            if (ready) break;
            SDL_Delay(100);
        }
        std::vector<float> buf(512 * 2, 0.0f);
        if (loaded > 0) {
            engine_->setPlaying(0, true);
            engine_->setPlaying(1, true);
            engine_->setCrossfader(0.5f);
            for (int k = 0; k < 20; ++k) engine_->renderMaster(buf.data(), 512);
            double sum = 0.0;
            for (float v : buf) sum += static_cast<double>(v) * v;
            const double rms = std::sqrt(sum / static_cast<double>(buf.size()));
            std::printf("selftest: rendered RMS=%.5f\n", rms);
        }
        for (int k = 0; k < 5; ++k) draw();
        if (loaded > 0) {
            // Scratch pad: fire each gesture and confirm the deck keeps its
            // nominal position (it must advance as if nothing happened).
            engine_->setTempo(0, 1.0);
            engine_->setPlaying(0, true);
            for (int k = 0; k < 50; ++k) engine_->renderMaster(buf.data(), 256);
            const int blocks = 300; // 300 * 256 frames = 1.6 s at 48 kHz
            for (int d = 0; d < 4; ++d) {
                const double p0 = engine_->deck(0).position;
                engine_->scratch(0, d);
                bool sawScratch = false;
                for (int k = 0; k < blocks; ++k) {
                    engine_->renderMaster(buf.data(), 256);
                    if (engine_->deck(0).scratching) sawScratch = true;
                }
                const double p1 = engine_->deck(0).position;
                const double expected = blocks * 256.0 / 48000.0;
                std::printf("selftest: scratch dir=%d saw=%d adv=%.3fs "
                            "expected=%.3fs\n",
                            d, sawScratch ? 1 : 0, p1 - p0, expected);
            }
        }
        if (loaded > 0) {
            const DeckSnapshot d0 = engine_->deck(0);
            std::printf("selftest: deckA bpm=%.1f key=%s beats=%d\n", d0.bpm, d0.key.c_str(),
                        d0.grid ? static_cast<int>(d0.grid->beats.size()) : 0);
            if (d0.grid) {
                std::printf("selftest: first beats:");
                for (int i = 0; i < 10 && i < static_cast<int>(d0.grid->beats.size()); ++i)
                    std::printf(" %.3f", d0.grid->beats[i]);
                std::printf("\n");
            }
        }
        if (loaded >= 2) {
            engine_->sync(1, 0);
            const DeckSnapshot d1 = engine_->deck(1);
            std::printf("selftest: sync deckB tempo=%.3f bpm=%.1f pos=%.2f\n", d1.tempo, d1.bpm,
                        d1.position);
            auto scroll = [](const DeckSnapshot& s) {
                return pxPerAudioSecond(s.tempo) * s.tempo;  // == kScrollPxPerSec
            };
            const DeckSnapshot a = engine_->deck(0);
            const DeckSnapshot b = engine_->deck(1);
            std::printf("selftest: A bpm=%.2f t=%.3f eff=%.2f scroll=%.2f | "
                        "B bpm=%.2f t=%.3f eff=%.2f scroll=%.2f\n",
                        a.bpm, a.tempo, a.bpm * a.tempo, scroll(a), b.bpm, b.tempo,
                        b.bpm * b.tempo, scroll(b));

            // Tempo-sync + gentle trim: simulate ~30 s and confirm no drift.
            auto nextReal = [](const DeckSnapshot& s) -> double {
                if (!s.grid || s.grid->beats.empty()) return -1.0;
                auto it = std::lower_bound(s.grid->beats.begin(), s.grid->beats.end(),
                                           s.position);
                if (it == s.grid->beats.end()) return -1.0;
                return (*it - s.position) / s.tempo;
            };
            auto phaseErr = [&]() -> double {
                const DeckSnapshot x = engine_->deck(0);
                const DeckSnapshot y = engine_->deck(1);
                if (x.bpm <= 0.0 || y.bpm <= 0.0) return -1.0;
                const double be = 60.0 / (x.bpm * x.tempo);
                double e = nextReal(y) - nextReal(x);
                e -= be * std::round(e / be);
                return e;
            };
            synced_[1] = true;
            pendingSync_[1] = false;
            auto step = [&]() {
                updateSync(engine_->deck(0), engine_->deck(1));
                engine_->renderMaster(buf.data(), 512);
            };
            for (int k = 0; k < 300; ++k) step();
            const double s0 = phaseErr();
            for (int k = 0; k < 1400; ++k) step();
            const double s1 = phaseErr();
            for (int k = 0; k < 1400; ++k) step();
            const double s2 = phaseErr();
            std::printf("selftest: sync phase err  0s=%.4f  ~15s=%.4f  ~30s=%.4f\n", s0, s1, s2);
        }
        std::printf("selftest: ok (tracks=%d, audio=%s)\n", loaded, audioOk_ ? "on" : "off");
        return 0;
    }

    if (audiotest) {
        engine_->setMasterGain(1.0f);
        engine_->setCrossfader(0.0f); // deck A only
        Uint32 latencyMs = 9999;
        if (loaded > 0) {
            engine_->setVolume(0, 1.0f);
            const Uint32 t0 = SDL_GetTicks();
            engine_->setPlaying(0, true);
            while (SDL_GetTicks() - t0 < 3000) {
                if (sink_->level() > 0.001f) { latencyMs = SDL_GetTicks() - t0; break; }
                SDL_Delay(1);
            }
        }
        const Uint32 start = SDL_GetTicks();
        while (SDL_GetTicks() - start < 800) {
            bool q = false;
            handleEvents(q);
            draw();
            SDL_Delay(16);
        }
        std::printf("audiotest: buffer=%d smp  first-audio=%ums  pulls=%lu  peak=%.4f  audio=%s  loaded=%d\n",
                    sink_->bufferSamples(), latencyMs, sink_->calls(), sink_->peak(),
                    audioOk_ ? "on" : "off", loaded);
        SDL_RendererInfo ri{};
        if (SDL_GetRendererInfo(renderer_, &ri) == 0) {
            std::printf("audiotest: renderer=%s  flags=%s%s%s\n", ri.name ? ri.name : "?",
                        (ri.flags & SDL_RENDERER_ACCELERATED) ? "accelerated " : "software ",
                        (ri.flags & SDL_RENDERER_PRESENTVSYNC) ? "vsync " : "",
                        (ri.flags & SDL_RENDERER_TARGETTEXTURE) ? "target " : "");
        }
        const char* ad = SDL_GetCurrentAudioDriver();
        std::printf("audiotest: audio-driver=%s\n", ad ? ad : "?");
        return 0;
    }

    bool quit = false;
    while (!quit) {
        const Uint32 frameStart = SDL_GetTicks();
        handleEvents(quit);
        draw();
        // Cap the UI at 60 fps. Without this the loop spins flat out when the
        // renderer falls back to software (no vsync), starving audio/input.
        const Uint32 elapsed = SDL_GetTicks() - frameStart;
        if (elapsed < 16) SDL_Delay(16 - elapsed);
    }
    return 0;
}

void App::handleEvents(bool& quit) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
            case SDL_QUIT:
                quit = true;
                break;
            case SDL_MOUSEBUTTONDOWN:
                if (e.button.button == SDL_BUTTON_LEFT) onMouseDown(e.button.x, e.button.y);
                break;
            case SDL_MOUSEBUTTONUP:
                if (e.button.button == SDL_BUTTON_LEFT) {
                    if (cueHeldDeck_ >= 0) { engine_->cueRelease(cueHeldDeck_); cueHeldDeck_ = -1; }
                    onMouseUp();
                }
                break;
            case SDL_MOUSEMOTION:
                if (drag_ != Drag::None) onMouseMove(e.motion.x, e.motion.y);
                break;
            case SDL_DROPFILE: {
                int mx = 0, my = 0;
                SDL_GetMouseState(&mx, &my);
                int deck = (mx < theme::W / 2) ? 0 : 1; // fallback: left/right
                if (layout_.waveStrip.contains(mx, my)) {
                    // Top half of the waveform strip = deck A, bottom = deck B.
                    deck = (my < layout_.waveStrip.y + layout_.waveStrip.h / 2) ? 0 : 1;
                }
                synced_[deck] = false;
                pendingSync_[deck] = false;
                engine_->setSynced(deck, false);
                if (!engine_->loadTrack(deck, e.drop.file)) {
                    std::fprintf(stderr, "%s\n", engine_->lastError().c_str());
                }
                SDL_free(e.drop.file);
                break;
            }
            case SDL_KEYDOWN:
                switch (e.key.keysym.sym) {
                    case SDLK_ESCAPE: quit = true; break;

                    // Y = mute/unmute deck B. TAB is the desktop browser key;
                    // on the device SELECT+START opens the browser.
                    case SDLK_y:
                        if (browserOpen_) startAnalyzeAll();
                        else toggleMute(1);
                        break;
                    case SDLK_x:
                        if (browserOpen_) toggleSortByBpm();
                        break;
                    case SDLK_TAB: toggleBrowser(); break;

                    // START: hold ~5 s to quit.
                    case SDLK_s:
                        if (!startHeld_) {
                            startHeld_ = true;
                            startQuit_ = false;
                            startDownMs_ = SDL_GetTicks();
                        }
                        break;

                    // D-pad up (key 'a'): sync deck A. Browser scrolling is
                    // handled by updateBrowserNav() so holding accelerates.
                    case SDLK_a:
                        if (!browserOpen_) toggleSync(0);
                        break;

                    // D-pad down (key 'c'): cue deck A (browser scroll polled).
                    case SDLK_c:
                        if (!browserOpen_ && !cueKeyHeld_[0]) {
                            cueKeyHeld_[0] = true;
                            engine_->cuePress(0);
                        }
                        break;

                    // D-pad right (key 'q'): play deck A.
                    case SDLK_q:
                        if (!browserOpen_) togglePlayDeck(0);
                        break;

                    // A button (key 'w'): browser load deck A, else play deck B.
                    case SDLK_w:
                        if (browserOpen_) activateBrowserItem(0);
                        else togglePlayDeck(1);
                        break;

                    // B button (key 'v'): browser load deck B, else cue deck B.
                    case SDLK_v:
                        if (browserOpen_) activateBrowserItem(1);
                        else if (!cueKeyHeld_[1]) {
                            cueKeyHeld_[1] = true;
                            engine_->cuePress(1);
                        }
                        break;

                    // X button (key 'd'): sync deck B to deck A.
                    case SDLK_d:
                        if (!browserOpen_) toggleSync(1);
                        break;

                    // Desktop mirror of the device mute/selection controls.
                    case SDLK_z:
                        if (!browserOpen_) toggleMute(0);
                        break;
                    case SDLK_5:
                        if (!browserOpen_) toggleControl(0);
                        break;
                    case SDLK_6:
                        if (!browserOpen_) toggleControl(1);
                        break;

                    // Shift+1/2 = deck A BPM +/-1, Shift+3/4 = deck B BPM +/-1.
                    // Without Shift these keep their browser-page/nudge roles.
                    case SDLK_1:
                        if (e.key.keysym.mod & KMOD_SHIFT) adjustBpm(0, 1);
                        else if (browserOpen_)
                            browserIndex_ = std::max(0, browserIndex_ - 10);
                        break;
                    case SDLK_2:
                        if (e.key.keysym.mod & KMOD_SHIFT) adjustBpm(0, -1);
                        else if (browserOpen_)
                            browserIndex_ = std::min<int>(
                                browserItemCount() - 1,
                                browserIndex_ + 10);
                        break;
                    case SDLK_3:
                        if (e.key.keysym.mod & KMOD_SHIFT) adjustBpm(1, 1);
                        else if (browserOpen_)
                            browserIndex_ = std::max(0, browserIndex_ - 10);
                        break;
                    case SDLK_4:
                        if (e.key.keysym.mod & KMOD_SHIFT) adjustBpm(1, -1);
                        else if (browserOpen_)
                            browserIndex_ = std::min<int>(
                                browserItemCount() - 1,
                                browserIndex_ + 10);
                        break;

                    // Desktop keyboard fallbacks for the browser.
                    case SDLK_UP:
                        if (!browserOpen_)
                            engine_->setMasterGain(engine_->masterGain() + 0.05f);
                        break;
                    case SDLK_DOWN:
                        if (!browserOpen_)
                            engine_->setMasterGain(engine_->masterGain() - 0.05f);
                        break;
                    case SDLK_LEFT:
                        if (!browserOpen_) engine_->setCrossfader(engine_->crossfader() - 0.05f);
                        break;
                    case SDLK_RIGHT:
                        if (!browserOpen_) engine_->setCrossfader(engine_->crossfader() + 0.05f);
                        break;

                    default: break;
                }
                break;
            case SDL_KEYUP:
                switch (e.key.keysym.sym) {
                    case SDLK_c:
                        if (cueKeyHeld_[0]) { cueKeyHeld_[0] = false; engine_->cueRelease(0); }
                        break;
                    case SDLK_v:
                        if (cueKeyHeld_[1]) { cueKeyHeld_[1] = false; engine_->cueRelease(1); }
                        break;
                    case SDLK_s:
                        // START released; only the 5 s hold quits (no tap action).
                        startHeld_ = false;
                        break;
                    default: break;
                }
                break;
            case SDL_CONTROLLERDEVICEADDED:
                if (!pad_) {
                    pad_ = SDL_GameControllerOpen(e.cdevice.which);
                    std::fprintf(stderr, "controller added: %s\n",
                                 pad_ ? SDL_GameControllerName(pad_) : "(open failed)");
                }
                break;
            case SDL_CONTROLLERDEVICEREMOVED:
                if (pad_ && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad_))
                                == e.cdevice.which) {
                    SDL_GameControllerClose(pad_);
                    pad_ = nullptr;
                }
                break;
            case SDL_CONTROLLERBUTTONDOWN:
                onPadButton(e.cbutton.button, true);
                break;
            case SDL_CONTROLLERBUTTONUP:
                onPadButton(e.cbutton.button, false);
                break;
            case SDL_CONTROLLERAXISMOTION:
                onPadAxis(e.caxis.axis, e.caxis.value);
                break;
            default:
                break;
        }
    }

    // Hold START (s) for 5 s to quit the port (keyboard/desktop).
    if (startHeld_ && !startQuit_ && (SDL_GetTicks() - startDownMs_) >= 5000) {
        startQuit_ = true;
        quit = true;
    }

    // MENU quits; SELECT and the shoulders are control modifiers now.
    updatePadExit(quit);
}

void App::onPadButton(int button, bool down) {
    std::fprintf(stderr, "pad b%d %s\n", button, down ? "down" : "up");

    switch (button) {
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
            if (down && !browserOpen_) togglePlayDeck(0);
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
            if (down && !browserOpen_) toggleMute(0);
            break;
        case SDL_CONTROLLER_BUTTON_A:
            if (down) { if (browserOpen_) activateBrowserItem(0); else togglePlayDeck(1); }
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
            if (!browserOpen_) {
                if (down) {
                    if (!cueKeyHeld_[0]) { cueKeyHeld_[0] = true; engine_->cuePress(0); }
                } else if (cueKeyHeld_[0]) {
                    cueKeyHeld_[0] = false; engine_->cueRelease(0);
                }
            }
            break;
        case SDL_CONTROLLER_BUTTON_B:
            if (browserOpen_) { if (down) activateBrowserItem(1); }
            else if (down) {
                if (!cueKeyHeld_[1]) { cueKeyHeld_[1] = true; engine_->cuePress(1); }
            } else if (cueKeyHeld_[1]) {
                cueKeyHeld_[1] = false; engine_->cueRelease(1);
            }
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP:
            if (!browserOpen_ && down) toggleSync(0);
            break;
        case SDL_CONTROLLER_BUTTON_X:
            if (down) {
                if (browserOpen_) toggleSortByBpm();
                else toggleSync(1);
            }
            break;
        case SDL_CONTROLLER_BUTTON_Y:  // browser: analyze all; else mute deck B
            if (down) {
                if (browserOpen_) startAnalyzeAll();
                else toggleMute(1);
            }
            break;
        case SDL_CONTROLLER_BUTTON_BACK:   // SELECT: modifier; SELECT+START tap/hold
            if (down) {
                backHeld_ = true;
                if (startBtnHeld_) {
                    startAltHeld_ = false;
                    padL1_ = padL2_ = padR1_ = padR2_ = false;
                    if (!comboActive_) {
                        comboActive_ = true;
                        comboQuit_ = false;
                        comboMs_ = SDL_GetTicks();
                    }
                }
            } else {
                backHeld_ = false;
                if (comboActive_) {
                    if (!comboQuit_) toggleBrowser();
                    comboActive_ = false;
                    comboQuit_ = false;
                }
            }
            break;
        case SDL_CONTROLLER_BUTTON_START:  // START: alt mode; SELECT+START tap/hold
            if (down) {
                startBtnHeld_ = true;
                if (backHeld_) {
                    startAltHeld_ = false;
                    padL1_ = padL2_ = padR1_ = padR2_ = false;
                    if (!comboActive_) {
                        comboActive_ = true;
                        comboQuit_ = false;
                        comboMs_ = SDL_GetTicks();
                    }
                } else {
                    startAltHeld_ = true;
                    padL1_ = padL2_ = padR1_ = padR2_ = false;
                }
            } else {
                startBtnHeld_ = false;
                startAltHeld_ = false;
                if (comboActive_) {
                    if (!comboQuit_) toggleBrowser();
                    comboActive_ = false;
                    comboQuit_ = false;
                }
            }
            break;
        case SDL_CONTROLLER_BUTTON_GUIDE:  // MENU = quit
            if (down) padGuideQuit_ = true;
            break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:  // L1: loop start A; SELECT+L1 scrub A
            if (down && startAltHeld_) { adjustBpm(0, 1); break; }
            if (browserOpen_) {
                if (down) {
                    const std::string p = browserParentPath();
                    if (!p.empty()) {
                        browserDir_ = p;
                        browserIndex_ = 0;
                        refreshBrowser();
                    }
                }
                break;
            }
            if (down) {
                if (backHeld_) padL1_ = true;   // SELECT + L1: scrub deck A forward
                else loopKey(0, false);         // plain L1: set loop start A
            } else {
                padL1_ = false;
            }
            break;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: // physical right inner = R2
            if (down && startAltHeld_) { adjustBpm(1, 1); break; }
            if (browserOpen_) {
                if (down)
                    browserIndex_ = std::min(browserItemCount() - 1,
                                             browserIndex_ + 10);
                break;
            }
            if (down) {
                if (backHeld_) padR2_ = true;   // SELECT + R2: scrub deck B forward
                else loopKey(1, false);         // plain R2: loop start B
            } else {
                padR2_ = false;
            }
            break;
        case SDL_CONTROLLER_BUTTON_LEFTSTICK: { // L3: hold to adjust, tap to zero
            const unsigned int now = SDL_GetTicks();
            if (down) {
                if (!browserOpen_) {
                    if (cursorBlock_[0] == kFilterBlock &&
                        now - lastTapUpMs_[0] < 350) {
                        filterResetPending_[0] = false;
                        filterLocked_[0] = !filterLocked_[0];
                        endControl(0);
                        lastTapUpMs_[0] = 0;
                    } else {
                        beginControl(0);
                        tapBlock_[0] = cursorBlock_[0];
                        tapMoved_[0] = false;
                        tapDownMs_[0] = now;
                    }
                }
            } else {
                const bool quick = controlActive_[0] && !tapMoved_[0] &&
                                   (now - tapDownMs_[0] < 350);
                if (quick) {
                    if (tapBlock_[0] == kFilterBlock) {
                        filterResetPending_[0] = true;
                        filterResetAt_[0] = now + 300;
                    } else {
                        resetBlock(0, tapBlock_[0]);
                    }
                }
                endControl(0);
                lastTapUpMs_[0] = now;
            }
            break;
        }
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK: { // R3: hold to adjust, tap to zero
            const unsigned int now = SDL_GetTicks();
            if (down) {
                if (!browserOpen_ && cursorBlock_[1] == kBreaksBlock &&
                    !controlActive_[1]) {
                    startBreak();
                } else if (!browserOpen_) {
                    if (cursorBlock_[1] == kFilterBlock &&
                        now - lastTapUpMs_[1] < 350) {
                        filterResetPending_[1] = false;
                        filterLocked_[1] = !filterLocked_[1];
                        endControl(1);
                        lastTapUpMs_[1] = 0;
                    } else {
                        beginControl(1);
                        tapBlock_[1] = cursorBlock_[1];
                        tapMoved_[1] = false;
                        tapDownMs_[1] = now;
                    }
                }
            } else {
                if (breakHeld_) { breakHeld_ = false; engine_->breakRelease(); }
                const bool quick = controlActive_[1] && !tapMoved_[1] &&
                                   (now - tapDownMs_[1] < 350);
                if (quick) {
                    if (tapBlock_[1] == kFilterBlock) {
                        filterResetPending_[1] = true;
                        filterResetAt_[1] = now + 300;
                    } else {
                        resetBlock(1, tapBlock_[1]);
                    }
                }
                endControl(1);
                lastTapUpMs_[1] = now;
            }
            break;
        }
        default: break;
    }
}

void App::onPadAxis(int axis, int value) {
    // Triggers are read from axis events; stick axes are polled in applySticks()
    // so we can do smooth relative control (deflect to change, release to hold).
    if (axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) {  // L2
        const bool pressed = value > 16000;
        if (pressed && !padL2Prev_) {
            if (startAltHeld_) adjustBpm(0, -1);
            else if (!browserOpen_ && !backHeld_) loopKey(0, true); // loop end/exit A
        }
        padL2_ = (!startAltHeld_ && backHeld_ && !browserOpen_) ? pressed : false;
        padL2Prev_ = pressed;
        return;
    }
    if (axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {  // physical right outer = R1
        const bool pressed = value > 16000;
        if (pressed && !padR1Prev_) {
            if (startAltHeld_) adjustBpm(1, -1);
            else if (!browserOpen_ && !backHeld_) loopKey(1, true); // loop end/exit B
        }
        padR1_ = (!startAltHeld_ && backHeld_ && !browserOpen_) ? pressed : false;
        padR1Prev_ = pressed;
        return;
    }
}

void App::toggleMute(int deck) {
    muted_[deck] = !muted_[deck];
    if (muted_[deck]) {
        preMuteVol_[deck] = engine_->deck(deck).volume;
        faderV_[deck] = 0.0f;
        engine_->setVolume(deck, 0.0f);
    } else {
        faderV_[deck] = preMuteVol_[deck] > 0.001f ? preMuteVol_[deck] : 1.0f;
        engine_->setVolume(deck, faderV_[deck]);
    }
    std::fprintf(stderr, "deck %c mute=%d\n", deck == 0 ? 'A' : 'B',
                 muted_[deck] ? 1 : 0);
}

void App::togglePlayDeck(int deck) {
    const bool was = engine_->deck(deck).playing;
    engine_->togglePlay(deck);
    if (!was && engine_->deck(deck).playing) lastStartedDeck_ = deck;
}

double App::breakTargetBpm(const DeckSnapshot& a, const DeckSnapshot& b) const {
    auto eff = [](const DeckSnapshot& d) {
        return (d.loaded && d.bpm > 0.0) ? d.bpm * d.tempo : 0.0;
    };
    const DeckSnapshot* order[2];
    if (lastStartedDeck_ == 0) { order[0] = &a; order[1] = &b; }
    else if (lastStartedDeck_ == 1) { order[0] = &b; order[1] = &a; }
    else { order[0] = &b; order[1] = &a; } // no play yet: prefer the pad's deck
    // 1) last-started deck if it is still playing, 2) the other playing deck,
    // 3) the last-started deck even if stopped, 4) 170 BPM.
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < 2; ++i) {
            const DeckSnapshot& d = *order[i];
            if (pass == 0 && !d.playing) continue;
            const double e = eff(d);
            if (e > 0.0) return e;
        }
    }
    return 170.0;
}

void App::startBreak() {
    breakHeld_ = true;
    const DeckSnapshot d0 = engine_->deck(0);
    const DeckSnapshot d1 = engine_->deck(1);
    engine_->breakPress(breakTargetBpm(d0, d1));
}

float App::stickX(int deck) const {
    if (!pad_) return 0.0f;
    const auto axis = deck == 0 ? SDL_CONTROLLER_AXIS_LEFTX
                                : SDL_CONTROLLER_AXIS_RIGHTX;
    const float v = SDL_GameControllerGetAxis(pad_, axis) / 32767.0f;
    return std::fabs(v) < 0.15f ? 0.0f : v;
}

float App::stickY(int deck) const {
    if (!pad_) return 0.0f;
    const auto axis = deck == 0 ? SDL_CONTROLLER_AXIS_LEFTY
                                : SDL_CONTROLLER_AXIS_RIGHTY;
    const float v = SDL_GameControllerGetAxis(pad_, axis) / 32767.0f;
    return std::fabs(v) < 0.15f ? 0.0f : v;
}

void App::beginControl(int deck) {
    if (controlActive_[deck]) return;
    controlActive_[deck] = true;
    navLatch_[deck] = true;  // stick must centre before cursor movement
}

void App::endControl(int deck) {
    if (controlActive_[deck] && deck == 0 && cursorBlock_[deck] == kDubBlock)
        engine_->dubSirenRelease(0);
    if (cursorBlock_[deck] == kSlipBlock) engine_->clearSlip(deck);
    controlActive_[deck] = false;
    navLatch_[deck] = true;
}

void App::toggleControl(int deck) {
    if (controlActive_[deck]) endControl(deck);
    else beginControl(deck);
}

void App::resetBlock(int deck, int block) {
    switch (block) {
        case 0: eqDb_[deck][2] = 0.0f; engine_->setEq(deck, 2, 0.0f); break; // HIGH
        case 3: eqDb_[deck][1] = 0.0f; engine_->setEq(deck, 1, 0.0f); break; // MID
        case 5: eqDb_[deck][0] = 0.0f; engine_->setEq(deck, 0, 0.0f); break; // LOW
        case 2:
            faderV_[deck] = 1.0f;   // centre / unity, not silence
            muted_[deck] = false;
            engine_->setVolume(deck, 1.0f);
            break;
        case 4:
            engine_->setFilter(deck, 0.0f);
            engine_->setDelay(deck, 0.0f);
            engine_->setReverb(deck, 0.0f);
            filterLocked_[deck] = false;
            break;
        case 1:
            if (deck == 0) {
                engine_->dubSirenRelease(0);
            } else {
                breakHeld_ = false;
                engine_->breakRelease();
            }
            break;
        case 6: engine_->clearSlip(deck); break;
        case 7: break; // scratch has no persistent parameter
        default: break;
    }
}

void App::adjustBpm(int deck, int delta) {
    const DeckSnapshot s = engine_->deck(deck);
    if (!s.loaded || s.bpm <= 0.0) return;

    // A manual BPM trim overrides tempo sync on that deck.
    synced_[deck] = false;
    pendingSync_[deck] = false;
    engine_->setSynced(deck, false);

    const double minBpm = s.bpm * 0.25;
    const double maxBpm = s.bpm * 4.0;
    const double target = std::clamp(s.bpm * s.tempo + static_cast<double>(delta),
                                     minBpm, maxBpm);
    engine_->setTempo(deck, target / s.bpm);
    std::fprintf(stderr, "deck %c bpm %.2f -> %.2f\n", deck == 0 ? 'A' : 'B',
                 s.bpm * s.tempo, target);
}

void App::stepBrowser(int delta) {
    const int n = browserItemCount();
    if (n <= 0) return;
    browserIndex_ = std::clamp(browserIndex_ + delta, 0, n - 1);
}

int App::browserItemCount() const {
    return (browserParent_ ? 1 : 0) + static_cast<int>(browserDirs_.size()) +
           static_cast<int>(browserTracks_.size());
}

std::string App::browserParentPath() const {
    namespace fs = std::filesystem;
    if (browserDir_.empty()) return {};
    std::string root = musicDir_;
    while (root.size() > 1 && root.back() == '/') root.pop_back();
    const std::string parent = fs::path(browserDir_).parent_path().string();
    if (parent.empty() || parent == browserDir_) return {};
    const bool inside = parent == root ||
        (parent.size() > root.size() && parent.compare(0, root.size(), root) == 0 &&
         parent[root.size()] == '/');
    return inside ? parent : std::string();
}

std::string App::browserPathAt(int idx) const {
    if (idx < 0 || idx >= browserItemCount()) return {};
    int i = idx;
    if (browserParent_) {
        if (i == 0) return browserParentPath();
        --i;
    }
    if (i < static_cast<int>(browserDirs_.size())) return browserDirs_[i];
    i -= static_cast<int>(browserDirs_.size());
    if (i >= 0 && i < static_cast<int>(browserTracks_.size())) return browserTracks_[i];
    return {};
}

bool App::browserIsFileAt(int idx) const {
    if (idx < 0 || idx >= browserItemCount()) return false;
    int i = idx;
    if (browserParent_) {
        if (i == 0) return false;
        --i;
    }
    return i >= static_cast<int>(browserDirs_.size());
}

void App::activateBrowserItem(int deck) {
    if (browserItemCount() == 0) return;
    const int idx = browserIndex_;
    if (browserParent_ && idx == 0) {
        const std::string p = browserParentPath();
        if (p.empty()) return;
        browserDir_ = p;
        browserIndex_ = 0;
        refreshBrowser();
        return;
    }
    const int i = idx - (browserParent_ ? 1 : 0);
    if (i >= 0 && i < static_cast<int>(browserDirs_.size())) {
        browserDir_ = browserDirs_[i];
        browserIndex_ = 0;
        refreshBrowser();
        return;
    }
    loadSelectedTrack(deck);
}

void App::updateBrowserNav() {
    if (!browserOpen_) {
        browserHoldDir_ = 0;
        browserRepeatCount_ = 0;
        return;
    }

    const Uint8* ks = SDL_GetKeyboardState(nullptr);
    bool up = ks[SDL_SCANCODE_UP] || ks[SDL_SCANCODE_A];
    bool down = ks[SDL_SCANCODE_DOWN] || ks[SDL_SCANCODE_C];
    if (pad_) {
        up = up || SDL_GameControllerGetButton(pad_, SDL_CONTROLLER_BUTTON_DPAD_UP);
        down = down || SDL_GameControllerGetButton(pad_, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    }
    const int dir = (up && !down) ? -1 : ((down && !up) ? 1 : 0);
    if (dir == 0) {
        browserHoldDir_ = 0;
        browserRepeatCount_ = 0;
        return;
    }

    const unsigned int now = SDL_GetTicks();
    if (dir != browserHoldDir_) {
        browserHoldDir_ = dir;
        browserRepeatCount_ = 0;
        stepBrowser(dir);
        browserNextRepeatMs_ = now + 300; // initial pause before auto-repeat
        return;
    }
    if (now < browserNextRepeatMs_) return;

    stepBrowser(dir);
    ++browserRepeatCount_;
    unsigned int interval = 180;
    if (browserRepeatCount_ > 1) {
        const unsigned int drop = static_cast<unsigned int>(browserRepeatCount_ - 1) * 15u;
        interval = drop >= 155u ? 25u : 180u - drop;
    }
    browserNextRepeatMs_ = now + interval;
}

void App::updatePadExit(bool& quit) {
    const unsigned int now = SDL_GetTicks();

    // MENU button quits immediately.
    if (padGuideQuit_) { padGuideQuit_ = false; quit = true; }

    // Short SELECT+START is the browser toggle; holding both quits the port.
    if (comboActive_ && !comboQuit_ && (now - comboMs_) >= 1200u) {
        comboQuit_ = true;
        quit = true;
    }

    for (int d = 0; d < IAudioEngine::DeckCount; ++d) {
        if (filterResetPending_[d] && now >= filterResetAt_[d]) {
            resetBlock(d, kFilterBlock);
            filterResetPending_[d] = false;
        }
    }
}

void App::applySticks() {
    if (!pad_ || browserOpen_) {
        stickLastMs_ = 0;
        navLatch_[0] = navLatch_[1] = false;
        if (engine_) {
            engine_->dubSirenRelease(0);
            breakHeld_ = false;
            engine_->breakRelease();
        }
        return;
    }

    const unsigned int now = SDL_GetTicks();
    if (stickLastMs_ == 0) { stickLastMs_ = now; return; }
    float dt = (now - stickLastMs_) / 1000.0f;
    stickLastMs_ = now;
    if (dt > 0.1f) dt = 0.1f;

    auto ax = [&](SDL_GameControllerAxis a) {
        return SDL_GameControllerGetAxis(pad_, a) / 32767.0f;
    };
    auto dz = [](float v) { return std::fabs(v) < 0.15f ? 0.0f : v; };
    const float lx = dz(ax(SDL_CONTROLLER_AXIS_LEFTX));
    const float ly = dz(-ax(SDL_CONTROLLER_AXIS_LEFTY)); // up = positive
    const float rx = dz(ax(SDL_CONTROLLER_AXIS_RIGHTX));
    const float ry = dz(-ax(SDL_CONTROLLER_AXIS_RIGHTY));

    // Cursor mode: one grid step per stick flick.
    auto navigate = [&](int deck, float x, float y) {
        const float mag = std::max(std::fabs(x), std::fabs(y));
        if (mag < 0.35f) { navLatch_[deck] = false; return; }
        if (navLatch_[deck]) return;
        navLatch_[deck] = true;
        int dir;
        if (std::fabs(x) > std::fabs(y)) dir = x > 0.0f ? 3 : 2; // right/left
        else dir = y > 0.0f ? 0 : 1;                             // up/down
        const int next = kNav[cursorBlock_[deck]][dir];
        if (next >= 0) {
            cursorBlock_[deck] = next;
            std::fprintf(stderr, "deck %c cursor=%d\n",
                         deck == 0 ? 'A' : 'B', next);
        }
    };

    // Control mode: the stick edits the highlighted block's parameter.
    auto adjust = [&](int deck, float y) {
        const int param = blockParam(cursorBlock_[deck]);
        if (param < 0) return;
        if (param == 0) {
            const float rate = 1.2f; // volume units per second at full deflection
            if (std::fabs(y) > 0.001f) {
                if (muted_[deck]) {
                    muted_[deck] = false;
                    faderV_[deck] = 0.0f;
                }
                faderV_[deck] = std::clamp(faderV_[deck] + y * rate * dt, 0.0f, 2.0f);
                engine_->setVolume(deck, faderV_[deck]);
            }
        } else {
            const float rate = 40.0f; // dB per second at full deflection
            const int band = param - 1;
            eqDb_[deck][band] = std::clamp(eqDb_[deck][band] + y * rate * dt,
                                           -24.0f, 12.0f);
            engine_->setEq(deck, band, eqDb_[deck][band]);
        }
    };

    // Scratch pad: in control mode a stick flick fires a scratch. One flick per
    // deflection (navLatch_ re-arms at centre), direction picks the gesture.
    auto scratchFlick = [&](int deck, float x, float y) {
        const float mag = std::max(std::fabs(x), std::fabs(y));
        if (mag < 0.35f) { navLatch_[deck] = false; return; }
        if (navLatch_[deck]) return;
        navLatch_[deck] = true;
        int dir;
        if (std::fabs(x) > std::fabs(y)) dir = x > 0.0f ? 3 : 2; // right/left
        else dir = y > 0.0f ? 0 : 1;                             // up/down
        engine_->scratch(deck, dir);
        std::fprintf(stderr, "deck %c scratch dir=%d\n",
                     deck == 0 ? 'A' : 'B', dir);
    };

    // Bipolar filter: stick left = low-pass, centre = open, right = high-pass.
    // Absolute position; L3/R3 while deflected latches it and leaves control.
    auto filterPad = [&](int deck, float x, float y) {
        const float ax = std::fabs(x), ay = std::fabs(y);
        if (ax < 0.15f && ay < 0.15f) return; // centred stick changes nothing
        filterLocked_[deck] = false;
        if (ax >= 0.15f) engine_->setFilter(deck, std::clamp(x, -1.0f, 1.0f));
        if (ay >= 0.15f) {
            const float uy = std::clamp(y, -1.0f, 1.0f);
            engine_->setDelay(deck, std::max(0.0f, uy));
            engine_->setReverb(deck, std::max(0.0f, -uy));
        }
    };

    // Slip roll: while L3/R3 is held, a stick direction picks a beat length and
    // the audio rolls; the live playhead keeps moving underneath. Releasing the
    // button drops back to the live position.
    auto slipPad = [&](int deck, float x, float y) {
        const DeckSnapshot s = engine_->deck(deck);
        if (!s.loaded) return;
        const float mag = std::max(std::fabs(x), std::fabs(y));
        if (mag < 0.35f) return;  // once rolling, keep it while the button is held
        int dir;
        if (std::fabs(x) > std::fabs(y)) dir = x > 0.0f ? 3 : 2; // right/left
        else dir = y > 0.0f ? 0 : 1;                             // up/down
        const double beats = dir == 0 ? 0.125 : dir == 2 ? 0.25
                           : dir == 1 ? 0.5   : 1.0;
        const double bpm = s.bpm > 1.0 ? s.bpm : 120.0;
        double start = slipStart_[deck];
        if (!s.slipActive) {
            start = s.position;
        } else if (beats == slipBeats_[deck]) {
            return;
        }
        double len = beats * 60.0 / bpm;
        if (s.duration > 0.0 && start + len > s.duration)
            start = std::max(0.0, s.duration - len);
        slipStart_[deck] = start;
        slipBeats_[deck] = beats;
        engine_->setSlip(deck, start, len);
        std::fprintf(stderr, "deck %c slip %.3f beats\n", deck ? 'B' : 'A', beats);
    };

    // Dub siren: continuous while the stick is held, release at centre.
    auto dubPad = [&](int deck, float x, float y) {
        if (deck != 0) return;
        const float mag = std::max(std::fabs(x), std::fabs(y));
        if (mag < 0.20f) { engine_->dubSirenRelease(0); return; }
        int dir;
        if (std::fabs(x) > std::fabs(y)) dir = x > 0.0f ? 3 : 2; // right/left
        else dir = y > 0.0f ? 0 : 1;                             // up/down
        engine_->dubSiren(0, dir, std::min(1.0f, mag));
    };

    if (controlActive_[0] && (std::fabs(lx) > 0.15f || std::fabs(ly) > 0.15f))
        tapMoved_[0] = true;
    if (controlActive_[1] && (std::fabs(rx) > 0.15f || std::fabs(ry) > 0.15f))
        tapMoved_[1] = true;

    if (controlActive_[0]) {
        if (cursorBlock_[0] == kDubBlock) dubPad(0, lx, ly);
        else if (cursorBlock_[0] == kScratchBlock) scratchFlick(0, lx, ly);
        else if (cursorBlock_[0] == kFilterBlock) filterPad(0, lx, ly);
        else if (cursorBlock_[0] == kSlipBlock) slipPad(0, lx, ly);
        else adjust(0, ly);
    } else {
        navigate(0, lx, ly);
    }
    auto breakSlipPad = [&](float x, float y) {
        const float mag = std::max(std::fabs(x), std::fabs(y));
        if (mag < 0.35f) { engine_->breakSlip(0.0); return; }
        int dir;
        if (std::fabs(x) > std::fabs(y)) dir = x > 0.0f ? 3 : 2;
        else dir = y > 0.0f ? 0 : 1;
        const double beats = dir == 0 ? 0.125 : dir == 2 ? 0.25
                           : dir == 1 ? 0.5   : 1.0;
        engine_->breakSlip(beats);
    };

    if (breakHeld_) {
        breakSlipPad(rx, ry);
    } else if (controlActive_[1]) {
        if (cursorBlock_[1] == kScratchBlock) scratchFlick(1, rx, ry);
        else if (cursorBlock_[1] == kFilterBlock) filterPad(1, rx, ry);
        else if (cursorBlock_[1] == kSlipBlock) slipPad(1, rx, ry);
        else adjust(1, ry);
    } else {
        navigate(1, rx, ry);
    }
}

void App::onMouseDown(int x, int y) {
    for (int i = 0; i < IAudioEngine::DeckCount; ++i) {
        const DeckLayout& d = layout_.deck[i];
        if (d.wave.contains(x, y)) {
            const Rect& w = d.wave;
            const DeckSnapshot s = engine_->deck(i);
            if (s.duration > 0.0) {
                const double pxPerSec = pxPerAudioSecond(s.tempo) *
                                        (static_cast<double>(w.w) / theme::W);
                const double target =
                    s.position + (x - (w.x + w.w / 2.0)) / pxPerSec;
                scrubStartPos_ = std::clamp(target, 0.0, s.duration);
                scrubStartX_ = x;
                drag_ = Drag::Scrub;
                dragDeck_ = i;
                applyDrag(x, y);
            }
            return;
        }
        for (int k = 0; k < 4; ++k) {
            if (!d.cell[k].contains(x, y)) continue;
            if (k <= 2) { drag_ = Drag::Eq; dragBand_ = k; }
            else { drag_ = Drag::Filter; }
            dragDeck_ = i;
            applyDrag(x, y);
            return;
        }
        if (d.volFader.contains(x, y)) {
            drag_ = Drag::DeckVol;
            dragDeck_ = i;
            applyDrag(x, y);
            return;
        }
    }
    for (int i = 0; i < IAudioEngine::DeckCount; ++i) {
        if (layout_.barSync[i].contains(x, y)) { toggleSync(i); return; }
    }
}

void App::onMouseMove(int x, int y) { applyDrag(x, y); }

void App::applyDrag(int x, int y) {
    switch (drag_) {
        case Drag::DeckVol: {
            const Rect& rc = layout_.deck[dragDeck_].volFader;
            const float n = std::clamp(1.0f - static_cast<float>(y - rc.y) /
                                                  static_cast<float>(rc.h), 0.0f, 1.0f);
            faderV_[dragDeck_] = n * 2.0f;
            muted_[dragDeck_] = false;
            engine_->setVolume(dragDeck_, faderV_[dragDeck_]);
            break;
        }
        case Drag::Eq: {
            const Rect& rc = layout_.deck[dragDeck_].cell[dragBand_];
            const float n = std::clamp(1.0f - static_cast<float>(y - rc.y) /
                                                  static_cast<float>(rc.h), 0.0f, 1.0f);
            engine_->setEq(dragDeck_, dragBand_, -12.0f + n * 24.0f);
            break;
        }
        case Drag::Filter: {
            const Rect& rc = layout_.deck[dragDeck_].cell[3];
            const float n = std::clamp(1.0f - static_cast<float>(y - rc.y) /
                                                  static_cast<float>(rc.h), 0.0f, 1.0f);
            engine_->setFilter(dragDeck_, n);
            break;
        }
        case Drag::Scrub: {
            const Rect& w = layout_.deck[dragDeck_].wave;
            const DeckSnapshot s = engine_->deck(dragDeck_);
            if (s.duration > 0.0) {
                const double pxPerSec = pxPerAudioSecond(s.tempo) *
                                        (static_cast<double>(w.w) / theme::W);
                double target = scrubStartPos_ - (x - scrubStartX_) / pxPerSec;
                target = std::clamp(target, 0.0, s.duration);
                engine_->seek(dragDeck_, target / s.duration);
            }
            break;
        }
        default:
            break;
    }
}

void App::toggleSync(int deck) {
    const int other = 1 - deck;
    if (synced_[deck]) {
        // Disengage but keep the current tempo; stop following the other deck.
        synced_[deck] = false;
        pendingSync_[deck] = false;
        engine_->setSynced(deck, false);
    } else {
        // Only one follower at a time (prevents the two decks chasing each other).
        if (synced_[other]) {
            synced_[other] = false;
            pendingSync_[other] = false;
            engine_->setSynced(other, false);
        }
        synced_[deck] = true;
        pendingSync_[deck] = true;
        engine_->setSynced(deck, true);
    }
}

void App::updateSync(const DeckSnapshot& a, const DeckSnapshot& b) {
    for (int i = 0; i < IAudioEngine::DeckCount; ++i) {
        const int m = 1 - i;
        const DeckSnapshot& me = (i == 0) ? a : b;
        const DeckSnapshot& src = (i == 0) ? b : a;

        // Apply the initial match once both decks are analysed.
        if (pendingSync_[i]) {
            if (me.grid && src.grid && me.bpm > 0.0 && src.bpm > 0.0) {
                engine_->sync(i, m);
                pendingSync_[i] = false;
            }
            continue;
        }
        if (!synced_[i]) continue;
        if (me.bpm <= 0.0 || src.bpm <= 0.0) continue;

        // Exact tempo match to the leader's effective BPM, folded by octaves to
        // the nearest of the follower's own BPM (fixes 70<->140 half-time
        // detection). No phase-trim PLL: that let the synced BPM wander. Phase
        // is aligned by jog nudge.
        double effFrom = src.bpm * src.tempo;
        if (effFrom <= 0.0) continue;
        double ratio = effFrom / me.bpm;
        while (ratio < 0.70710678) { effFrom *= 2.0; ratio *= 2.0; }
        while (ratio >= 1.41421356) { effFrom /= 2.0; ratio /= 2.0; }
        const double base = effFrom / me.bpm;
        if (std::fabs(base - me.tempo) > 0.00005) engine_->setTempo(i, base);
    }
}

void App::draw() {
    // Jog nudge: poll held keys each frame so a tap is a small nudge and a hold
    // scrolls continuously. 1/2 = deck A forward/back, 3/4 = deck B forward/back.
    {
        const Uint8* ks = SDL_GetKeyboardState(nullptr);
        const bool shift = ks[SDL_SCANCODE_LSHIFT] || ks[SDL_SCANCODE_RSHIFT];
        int aDir = 0, bDir = 0;
        if (!browserOpen_) {
            if (!shift) {
                aDir = (ks[SDL_SCANCODE_1] ? 1 : 0) - (ks[SDL_SCANCODE_2] ? 1 : 0);
                bDir = (ks[SDL_SCANCODE_3] ? 1 : 0) - (ks[SDL_SCANCODE_4] ? 1 : 0);
            }
            if (!startAltHeld_ && backHeld_) { // SELECT + shoulders = scrub
                if (padL1_) aDir = 1;  // L1 scrub deck A forward
                if (padL2_) aDir = -1; // L2 scrub deck A back
                if (padR2_) bDir = 1;  // R2 scrub deck B forward
                if (padR1_) bDir = -1; // R1 scrub deck B back
            }
        }
        engine_->nudge(0, aDir);
        engine_->nudge(1, bDir);
    }

    applySticks();
    updateBrowserNav();

    // One snapshot per deck per frame: the UI and sync logic share it, so the
    // audio thread sees minimal contention on the deck mutex.
    DeckSnapshot snapA = engine_->deck(0);
    DeckSnapshot snapB = engine_->deck(1);
    snapA.filterLocked = filterLocked_[0];
    snapB.filterLocked = filterLocked_[1];
    if (breakHeld_) engine_->breakSetTarget(breakTargetBpm(snapA, snapB));
    updateSync(snapA, snapB);

    // Diagnostics: opt-in only. The old unconditional log wrote to the SD card
    // twice a second, adding I/O jitter on the handheld.
    {
        static const bool debugLog = std::getenv("DJ_DEBUG_LOG") != nullptr;
        static Uint32 lastLog = 0;
        const Uint32 now = SDL_GetTicks();
        if (debugLog && now - lastLog > 500) {
            lastLog = now;
            std::FILE* fp = std::fopen("dj_debug.log", "a");
            if (fp) {
                const DeckSnapshot& sa = snapA;
                const DeckSnapshot& sb = snapB;
                double perr = 0.0;
                bool havePerr = false;
                if (sa.grid && sb.grid && !sa.grid->beats.empty() &&
                    !sb.grid->beats.empty() && sa.bpm > 0.0 && sb.bpm > 0.0) {
                    auto nr = [](const DeckSnapshot& s) -> double {
                        auto it = std::lower_bound(s.grid->beats.begin(),
                                                   s.grid->beats.end(), s.position);
                        if (it == s.grid->beats.end()) return -1.0;
                        return (*it - s.position) / s.tempo;
                    };
                    const double na = nr(sa), nb = nr(sb);
                    if (na >= 0.0 && nb >= 0.0) {
                        const double be = 60.0 / (sa.bpm * sa.tempo);
                        double e = nb - na;
                        e -= be * std::round(e / be);
                        perr = e;
                        havePerr = true;
                    }
                }
                for (int i = 0; i < IAudioEngine::DeckCount; ++i) {
                    const DeckSnapshot& s = (i == 0) ? snapA : snapB;
                    const double pxps = pxPerAudioSecond(s.tempo);
                    std::fprintf(fp,
                                 "t=%u p%d bpm=%.3f tempo=%.4f eff=%.3f pxps=%.2f "
                                 "scroll=%.2f perr=%.4f pos=%.3f play=%d sync=%d beats=%d\n",
                                 now, i, s.bpm, s.tempo, s.bpm * s.tempo, pxps,
                                 pxps * s.tempo, havePerr ? perr : 0.0, s.position,
                                 s.playing ? 1 : 0, s.synced ? 1 : 0,
                                 s.grid ? static_cast<int>(s.grid->beats.size()) : -1);
                }
                std::fclose(fp);
            }
        }
    }

    if (sink_) meter_ = std::max(sink_->level(), meter_ * 0.85f);
    ui::draw(renderer_, snapA, snapB, layout_, *text_, meter_,
             engine_->limiterReduction() < 0.999f, engine_->lastError(),
             cursorBlock_[0], controlActive_[0], cursorBlock_[1],
             controlActive_[1], muted_[0], muted_[1]);
    if (browserOpen_) drawBrowser();
    SDL_RenderPresent(renderer_);
}

void App::refreshBrowser() {
    namespace fs = std::filesystem;

    std::string sel;
    if (browserIndex_ >= 0 && browserIndex_ < browserItemCount())
        sel = browserPathAt(browserIndex_);

    browserDirs_.clear();
    browserTracks_.clear();
    browserParent_ = false;
    if (musicDir_.empty()) { browserIndex_ = 0; return; }

    std::string root = musicDir_;
    while (root.size() > 1 && root.back() == '/') root.pop_back();
    std::error_code ec;
    if (!fs::is_directory(root, ec)) { browserIndex_ = 0; return; }

    const bool inside = !browserDir_.empty() &&
        (browserDir_ == root ||
         (browserDir_.size() > root.size() &&
          browserDir_.compare(0, root.size(), root) == 0 &&
          browserDir_[root.size()] == '/'));
    if (!inside || !fs::is_directory(browserDir_, ec)) browserDir_ = root;

    auto isAudio = [](std::string ext) {
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return ext == ".wav" || ext == ".mp3" || ext == ".flac" || ext == ".ogg" ||
               ext == ".opus" || ext == ".m4a" || ext == ".aac" || ext == ".aiff" ||
               ext == ".aif" || ext == ".wma";
    };

    for (const auto& e : fs::directory_iterator(
             browserDir_, fs::directory_options::skip_permission_denied, ec)) {
        if (ec) { ec.clear(); continue; }
        const std::string fname = e.path().filename().string();
        if (!fname.empty() && fname[0] == '.') continue;
        std::error_code fec;
        if (e.is_directory(fec) && !fec) {
            browserDirs_.push_back(e.path().string());
        } else if (e.is_regular_file(fec) && !fec) {
            if (isAudio(e.path().extension().string()))
                browserTracks_.push_back(e.path().string());
        }
    }

    browserParent_ = (browserDir_ != root);
    sortBrowser();
    if (!sel.empty()) {
        for (int i = 0; i < browserItemCount(); ++i) {
            if (browserPathAt(i) == sel) { browserIndex_ = i; break; }
        }
    }
    if (browserIndex_ >= browserItemCount()) browserIndex_ = 0;
    std::fprintf(stderr, "browser: %s (%zu folders, %zu tracks)\n",
                 browserDir_.c_str(), browserDirs_.size(), browserTracks_.size());
}

void App::loopKey(int deck, bool setEnd) {
    const DeckSnapshot d = engine_->deck(deck);
    if (!d.loaded) return;

    if (setEnd) {
        // Second press on the end button leaves the loop.
        if (d.loopActive) {
            engine_->clearLoop(deck);
            loopArmed_[deck] = false;
            return;
        }
        if (!loopArmed_[deck]) return;
        const double bpm = d.bpm > 1.0 ? d.bpm : 120.0;
        double elapsed = d.position - loopStartSec_[deck];
        if (elapsed <= 0.0) return;
        const double beats = elapsed * bpm / 60.0;
        static const double kDiv[] = {0.125, 0.25, 0.5, 1.0, 2.0, 3.0, 4.0};
        double best = kDiv[0];
        for (double v : kDiv)
            if (std::fabs(beats - v) < std::fabs(beats - best)) best = v;
        const double len = best * 60.0 / bpm;  // source seconds
        double start = loopStartSec_[deck];
        if (d.duration > 0.0 && start + len > d.duration)
            start = std::max(0.0, d.duration - len);
        const double end = start + len;
        if (end > start + 0.02) {
            engine_->setLoop(deck, start, end);
            loopStartSec_[deck] = start;
        }
        loopArmed_[deck] = false;
        return;
    }

    // Start exactly at the playhead; only the loop length is quantised.
    engine_->clearLoop(deck);
    double start = d.position;
    if (start < 0.0) start = 0.0;
    if (d.duration > 0.0 && start > d.duration) start = d.duration;
    loopStartSec_[deck] = start;
    loopArmed_[deck] = true;
}

void App::toggleBrowser() {
    browserOpen_ = !browserOpen_;
    if (browserOpen_) refreshBrowser();
}

void App::loadSelectedTrack(int deck) {
    if (!browserIsFileAt(browserIndex_)) return;

    // Don't allow loading onto a deck that is currently playing.
    if (engine_->deck(deck).playing) {
        std::fprintf(stderr, "load deck %d refused (playing)\n", deck);
        return;
    }

    // Finish any previous load on this deck, then decode in the background so the
    // UI keeps responding (browser, exit combo) while the track loads.
    if (loader_[deck].joinable()) loader_[deck].join();

    const std::string path = browserPathAt(browserIndex_);
    if (path.empty()) return;
    synced_[deck] = false;
    pendingSync_[deck] = false;
    loopArmed_[deck] = false;
    engine_->setSynced(deck, false);
    engine_->clearLoop(deck);
    browserOpen_ = false; // loading a track closes the browser
    std::fprintf(stderr, "load deck %d: %s\n", deck, path.c_str());

    loader_[deck] = std::thread([this, deck, path]() {
#ifndef _WIN32
        // Decode/peak work must not starve the 256-frame audio callback.
        setpriority(PRIO_PROCESS, 0, 10);
#endif
        if (engine_->loadTrackQuiet(deck, path)) {
            const DeckSnapshot s = engine_->deck(deck);
            if (s.bpm > 0.0) {
                std::lock_guard<std::mutex> lock(bpmMutex_);
                bpmCache_[path] = s.bpm;
                bpmDirty_.store(true);
            }
        } else {
            std::fprintf(stderr, "load deck %d failed\n", deck);
        }
    });
}

void App::loadBpmCache() {
    std::unordered_map<std::string, double> idx;
    AnalysisCache::loadBpmIndex(idx);

    // One-time migration of the old (v0.1.14/15) music-folder BPM file. It has
    // BPM only, so seed a uniform 0-based grid; the deck extends it on load.
    if (!musicDir_.empty()) {
        std::string legacy = musicDir_;
        if (legacy.back() != '/') legacy += '/';
        legacy += ".bpm_cache.tsv";
        std::ifstream lf(legacy);
        if (lf) {
            std::string line;
            while (std::getline(lf, line)) {
                const size_t tab = line.find('\t');
                if (tab == std::string::npos) continue;
                double bpm = 0.0;
                try { bpm = std::stod(line.substr(0, tab)); } catch (...) { continue; }
                if (bpm <= 0.0 || tab + 1 >= line.size()) continue;
                const std::string path = line.substr(tab + 1);
                if (idx.find(path) != idx.end()) continue;
                Analysis a;
                a.bpm = bpm;
                a.grid.bpm = bpm;
                const double beat = 60.0 / bpm;
                a.grid.beats = {0.0, beat};
                a.grid.downbeatOffset = 0;
                a.grid.downbeat = {1, 0};
                AnalysisCache::save(path, a);
                idx[path] = bpm;
            }
        }
    }

    std::lock_guard<std::mutex> lock(bpmMutex_);
    bpmCache_ = std::move(idx);
}

double App::bpmFor(const std::string& path) const {
    std::lock_guard<std::mutex> lock(bpmMutex_);
    const auto it = bpmCache_.find(path);
    return it == bpmCache_.end() ? 0.0 : it->second;
}

void App::sortBrowser() {
    std::string sel;
    if (browserIndex_ >= 0 && browserIndex_ < browserItemCount())
        sel = browserPathAt(browserIndex_);

    std::sort(browserDirs_.begin(), browserDirs_.end(),
              [](const std::string& a, const std::string& b) {
                  return std::filesystem::path(a).filename().string() <
                         std::filesystem::path(b).filename().string();
              });

    if (browserSortBpm_) {
        std::unordered_map<std::string, double> cache;
        {
            std::lock_guard<std::mutex> lock(bpmMutex_);
            cache = bpmCache_;
        }
        auto bpmOf = [&](const std::string& p) {
            const auto it = cache.find(p);
            return it == cache.end() ? 0.0 : it->second;
        };
        std::stable_sort(browserTracks_.begin(), browserTracks_.end(),
                         [&](const std::string& a, const std::string& b) {
                             const double ba = bpmOf(a), bb = bpmOf(b);
                             if (ba <= 0.0 && bb <= 0.0)
                                 return std::filesystem::path(a).filename().string() <
                                        std::filesystem::path(b).filename().string();
                             if (ba <= 0.0) return false;
                             if (bb <= 0.0) return true;
                             if (ba != bb) return ba < bb;
                             return std::filesystem::path(a).filename().string() <
                                    std::filesystem::path(b).filename().string();
                         });
    } else {
        std::sort(browserTracks_.begin(), browserTracks_.end(),
                  [](const std::string& a, const std::string& b) {
                      return std::filesystem::path(a).filename().string() <
                             std::filesystem::path(b).filename().string();
                  });
    }

    browserBpm_.assign(browserTracks_.size(), 0.0);
    {
        std::lock_guard<std::mutex> lock(bpmMutex_);
        for (size_t i = 0; i < browserTracks_.size(); ++i) {
            auto it = bpmCache_.find(browserTracks_[i]);
            if (it != bpmCache_.end()) browserBpm_[i] = it->second;
        }
    }

    if (!sel.empty()) {
        for (int i = 0; i < browserItemCount(); ++i) {
            if (browserPathAt(i) == sel) { browserIndex_ = i; return; }
        }
    }
    const int n = browserItemCount();
    browserIndex_ = n > 0 ? std::clamp(browserIndex_, 0, n - 1) : 0;
}

void App::toggleSortByBpm() {
    browserSortBpm_ = !browserSortBpm_;
    sortBrowser();
}

void App::startAnalyzeAll() {
    if (analyzeRunning_.load()) {
        analyzeCancel_.store(true);
        return;
    }
    if (analyzer_.joinable()) analyzer_.join();

    namespace fs = std::filesystem;
    auto isAudio = [](std::string ext) {
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return ext == ".wav" || ext == ".mp3" || ext == ".flac" || ext == ".ogg" ||
               ext == ".opus" || ext == ".m4a" || ext == ".aac" || ext == ".aiff" ||
               ext == ".aif" || ext == ".wma";
    };

    std::vector<std::string> all;
    std::error_code ec;
    for (const auto& e : fs::recursive_directory_iterator(
             musicDir_, fs::directory_options::skip_permission_denied, ec)) {
        if (ec) { ec.clear(); continue; }
        if (!e.is_regular_file()) continue;
        if (isAudio(e.path().extension().string())) all.push_back(e.path().string());
    }

    std::vector<std::string> todo;
    {
        std::lock_guard<std::mutex> lock(bpmMutex_);
        for (const auto& p : all) {
            if (bpmCache_.find(p) == bpmCache_.end()) todo.push_back(p);
        }
    }
    if (todo.empty()) {
        std::fprintf(stderr, "browser: all tracks already have BPM\n");
        return;
    }

    analyzeCancel_.store(false);
    analyzeRunning_.store(true);
    analyzeDone_.store(0);
    analyzeTotal_.store(static_cast<int>(todo.size()));
    bpmDirty_.store(true);
    std::fprintf(stderr, "browser: analyzing %zu tracks (2 workers, 45 s each)\n",
                 todo.size());

    analyzer_ = std::thread([this, todo]() {
        std::atomic<size_t> next{0};
        auto worker = [&]() {
#ifndef _WIN32
            setpriority(PRIO_PROCESS, 0, 10);
#endif
            while (!analyzeCancel_.load()) {
                const size_t i = next.fetch_add(1);
                if (i >= todo.size()) break;
                Analysis cached;
                if (AnalysisCache::load(todo[i], cached)) {
                    std::lock_guard<std::mutex> lock(bpmMutex_);
                    bpmCache_[todo[i]] = cached.bpm;
                } else {
                    std::vector<float> pcm;
                    long long frames = 0;
                    std::string err;
                    // BPM only needs the first 45 s; do not decode whole tracks.
                    if (AudioFile::load(todo[i], 22050, pcm, frames, err, 45.0) &&
                        frames > 0) {
                        const Analysis a = detectBrickBpm(pcm, frames, 22050);
                        if (a.bpm > 0.0) {
                            AnalysisCache::save(todo[i], a);
                            std::lock_guard<std::mutex> lock(bpmMutex_);
                            bpmCache_[todo[i]] = a.bpm;
                        }
                    }
                }
                analyzeDone_.fetch_add(1);
                bpmDirty_.store(true);
            }
        };
        std::thread w1(worker);
        std::thread w2(worker);
        w1.join();
        w2.join();
        analyzeRunning_.store(false);
        bpmDirty_.store(true);
        std::fprintf(stderr, "browser: analysis done\n");
    });
}

void App::drawBrowser() {
    namespace fs = std::filesystem;
    const int W = theme::W, H = theme::H;
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 235);
    SDL_Rect full{0, 0, W, H};
    SDL_RenderFillRect(renderer_, &full);

    const SDL_Color white{235, 235, 235, 255};
    const SDL_Color dim{150, 150, 150, 255};
    const SDL_Color selBg{40, 150, 90, 255};
    const SDL_Color selFg{0, 0, 0, 255};

    if (bpmDirty_.exchange(false)) sortBrowser();

    text_->text("SELECT TRACK", 12, 6, white);

    std::string rel;
    if (!musicDir_.empty() && browserDir_.size() >= musicDir_.size() &&
        browserDir_.compare(0, musicDir_.size(), musicDir_) == 0)
        rel = browserDir_.substr(musicDir_.size());
    if (rel.empty()) rel = "/";
    std::string hdr = "BROWSE " + rel;
    while (!hdr.empty() && text_->tinyW(hdr) > W - 240) hdr.erase(hdr.begin());
    text_->tiny(hdr, 230, 6, dim);

    if (analyzeRunning_.load()) {
        char st[96];
        std::snprintf(st, sizeof st, "ANALYZING %d/%d   Y=%s",
                      analyzeDone_.load(), analyzeTotal_.load(),
                      analyzeCancel_.load() ? "CANCELLING" : "CANCEL");
        text_->tiny(st, 12, 28, white);
    } else {
        std::string hint =
            std::string("UP/DOWN  A/B OPEN/LOAD  L1 BACK  R2 PAGE  X=SORT ") +
            (browserSortBpm_ ? "BPM" : "NAME") +
            "  Y=ANALYZE ALL  SELECT+START=CLOSE";
        while (!hint.empty() && text_->tinyW(hint) > W - 24) hint.pop_back();
        text_->tiny(hint, 12, 28, dim);
    }

    const int top = 52, rowH = 19;
    const int rows = (H - top - 8) / rowH;
    const int n = browserItemCount();
    if (n == 0) {
        text_->text("EMPTY FOLDER", 12, top, dim);
        return;
    }

    int startRow = browserIndex_ - rows / 2;
    if (startRow < 0) startRow = 0;
    if (startRow > n - rows) startRow = std::max(0, n - rows);

    for (int r = 0; r < rows && startRow + r < n; ++r) {
        const int idx = startRow + r;
        const int y = top + r * rowH;
        const std::string path = browserPathAt(idx);
        const bool parent = browserParent_ && idx == 0;
        const bool isFile = browserIsFileAt(idx);

        std::string name;
        if (parent) {
            name = "..  BACK";
        } else if (!isFile) {
            name = fs::path(path).filename().string() + "/";
        } else {
            char bpmPrefix[16];
            const int ti = idx - (browserParent_ ? 1 : 0) -
                           static_cast<int>(browserDirs_.size());
            const double bpm = (ti >= 0 && ti < static_cast<int>(browserBpm_.size()))
                                    ? browserBpm_[ti] : 0.0;
            if (bpm > 0.0) std::snprintf(bpmPrefix, sizeof bpmPrefix, "%3.0f  ", bpm);
            else std::snprintf(bpmPrefix, sizeof bpmPrefix, " --   ");
            name = std::string(bpmPrefix) + fs::path(path).filename().string();
        }
        while (!name.empty() && text_->tinyW(name) > W - 24) name.pop_back();

        if (idx == browserIndex_) {
            SDL_SetRenderDrawColor(renderer_, selBg.r, selBg.g, selBg.b, 255);
            SDL_Rect sel{8, y - 1, W - 16, rowH};
            SDL_RenderFillRect(renderer_, &sel);
        }
        text_->tiny(name, 12, y, idx == browserIndex_ ? selFg : white);
    }
}

} // namespace dj
