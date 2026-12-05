#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "Layout.h"

struct SDL_Window;
struct SDL_Renderer;
struct _SDL_GameController;

namespace dj {

class Engine;
class SdlSink;
class TextRenderer;
struct DeckSnapshot;

class App {
public:
    App();
    ~App();

    bool init();
    int run(const std::vector<std::string>& args);

private:
    enum class Drag { None, DeckVol, Eq, Filter, Scrub };

    void handleEvents(bool& quit);
    void onMouseDown(int x, int y);
    void onMouseMove(int x, int y);
    void onMouseUp() { drag_ = Drag::None; }
    void onPadButton(int button, bool down);
    void onPadAxis(int axis, int value);
    void updatePadExit(bool& quit);
    void applySticks();
    void toggleSync(int deck);
    void updateSync(const DeckSnapshot& a, const DeckSnapshot& b);
    void applyDrag(int x, int y);
    void draw();
    void toggleMute(int deck);
    void beginControl(int deck);
    void endControl(int deck);
    void toggleControl(int deck);
    void resetBlock(int deck, int block);
    void startBreak();
    void togglePlayDeck(int deck);
    double breakTargetBpm(const DeckSnapshot& a, const DeckSnapshot& b) const;
    float stickX(int deck) const;
    float stickY(int deck) const;
    void adjustBpm(int deck, int delta);
    void stepBrowser(int delta);
    void updateBrowserNav();

    // Track browser.
    void refreshBrowser();
    void toggleBrowser();
    void loopKey(int deck, bool setEnd);
    void loadSelectedTrack(int deck);
    void activateBrowserItem(int deck);
    int browserItemCount() const;
    std::string browserPathAt(int idx) const;
    bool browserIsFileAt(int idx) const;
    std::string browserParentPath() const;
    void drawBrowser();
    void toggleSortByBpm();
    void startAnalyzeAll();
    void sortBrowser();
    void loadBpmCache();
    double bpmFor(const std::string& path) const;

    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;

    std::unique_ptr<Engine> engine_;
    std::unique_ptr<SdlSink> sink_;
    std::unique_ptr<TextRenderer> text_;

    Layout layout_;
    Drag drag_ = Drag::None;
    int dragDeck_ = 0;
    int dragBand_ = 0;
    bool audioOk_ = false;
    float meter_ = 0.0f;

    double scrubStartPos_ = 0.0;
    int scrubStartX_ = 0;
    bool pendingSync_[2] = {false, false};
    bool synced_[2] = {false, false};
    int cueHeldDeck_ = -1;              // deck whose CUE button is held (mouse)
    bool cueKeyHeld_[2] = {false, false}; // keyboard C/V press state per deck

    std::string musicDir_;
    std::vector<std::string> browserTracks_;  // audio files in browserDir_
    std::vector<double> browserBpm_;          // cached per-row BPM
    std::vector<std::string> browserDirs_;    // subfolders in browserDir_
    std::string browserDir_;                  // current folder
    bool browserParent_ = false;              // show a ".. BACK" row
    int browserIndex_ = 0;
    bool browserOpen_ = false;
    bool browserSortBpm_ = false;

    // Browser BPM cache (path -> detected BPM) and the analyze-all worker.
    std::unordered_map<std::string, double> bpmCache_;
    mutable std::mutex bpmMutex_;
    std::thread analyzer_;
    std::atomic<bool> analyzeRunning_{false};
    std::atomic<bool> analyzeCancel_{false};
    std::atomic<int> analyzeDone_{0};
    std::atomic<int> analyzeTotal_{0};
    std::atomic<bool> bpmDirty_{false};

    // Hold START (mapped to 's') for 5 s to quit; a short tap still toggles sync.
    bool startHeld_ = false;
    bool startQuit_ = false;
    unsigned int startDownMs_ = 0;

    // Direct SDL game controller (device buttons; bypasses gptokeyb).
    _SDL_GameController* pad_ = nullptr;
    bool padL1_ = false, padL2_ = false, padR1_ = false, padR2_ = false;
    bool padStart_ = false, padBack_ = false;
    bool padStartPrev_ = false;
    bool startAltHeld_ = false;  // START held (alone): shoulders trim BPM
    double loopStartSec_[2] = {0.0, 0.0};
    bool   loopArmed_[2] = {false, false};
    bool padL2Prev_ = false, padR1Prev_ = false;
    bool exitComboHeld_ = false;
    unsigned int exitComboMs_ = 0;

    // One stick per deck. L3/R3 toggles the highlighted block between cursor
    // mode (stick moves the highlight) and control mode (stick edits it).
    // Blocks: 0 LOW, 1 MID, 2 VOL, 3 HIGH, 4 FILTER, 5-7 bottom row.
    float faderV_[2] = {1.0f, 1.0f};   // 1.0 = 0 dB (centre)
    float eqDb_[2][3] = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}};
    int cursorBlock_[2] = {0, 0};
    bool controlActive_[2] = {false, false};
    bool navLatch_[2] = {false, false};
    bool muted_[2] = {false, false};
    bool filterLocked_[2] = {false, false};
    unsigned int lastTapUpMs_[2] = {0, 0}; // FILTER double-tap = latch
    bool tapMoved_[2] = {false, false};
    unsigned int tapDownMs_[2] = {0, 0};
    int tapBlock_[2] = {-1, -1};
    bool filterResetPending_[2] = {false, false};
    unsigned int filterResetAt_[2] = {0, 0};
    double slipStart_[2] = {0.0, 0.0};
    double slipBeats_[2] = {0.0, 0.0};
    int lastStartedDeck_ = -1;
    bool breakHeld_ = false;
    float preMuteVol_[2] = {1.0f, 1.0f};
    unsigned int stickLastMs_ = 0;

    // Accelerating browser scroll while D-pad up/down is held.
    int browserHoldDir_ = 0;
    unsigned int browserNextRepeatMs_ = 0;
    int browserRepeatCount_ = 0;

    // SELECT modifier: tap SELECT+START = browser, hold ~1.2 s = quit.
    bool padGuideQuit_ = false;
    bool backHeld_ = false, backQuit_ = false;
    bool startBtnHeld_ = false;             // physical START held
    bool comboActive_ = false, comboQuit_ = false;
    unsigned int comboMs_ = 0;               // SELECT+START hold -> quit
    unsigned int backDownMs_ = 0;

    // Background track loaders (decode off the UI thread so the browser stays live).
    std::thread loader_[2];
};

} // namespace dj
