#pragma once
#include "../Media/media.h"
#include "../Graphics/graphics.h"
#include "../Graphics/nak.h"
#include "msl_header.h"
#include "scenario.h"
#include "../Graphics/mms.h"

struct Movie : ScenarioState, MmsState, GraphicsState
{
    bool mms = false, kit = false, mm11 = false;
    MslHeader header;
    bool intro = false;
    const Bytes &b;
    std::vector<Frame> images;
    std::vector<std::size_t> palettes;
    std::vector<SoundClip> sounds;
    std::string script;
    std::size_t pc = 0, scriptEntry = 0;
    int tick = 0, wait = 0, rate = 0;
    double hz = 30;
    bool visible = true, finished = false;

    // Construction and playback
    Movie(const Bytes &data);
    void beginPlayback();
    std::wstring_view titlePrefix() const;
    void prepareAudio() const;

    // Image decoding and composition (graphics.cpp)
    void applyPalette(int n, int bank = 0);
    void draw(int n, int offset = 0);
    void drawAK5(Frame frame);
    void rectangle(bool move, int x, int y);
    void render(std::vector<DWORD> &pixels);

    // MMS presentation and timing (mms.cpp)
    void mixPalette();
    int chooseMmsChannel(int requested) const;
    void compositeWindow(const Window &view);
    void presentMms();
    void renderMms(std::vector<DWORD> &pixels) const;
    void mmsBlock(int x, int y, bool clear, bool combine = false);
    int countRate() const;
    void resetMmsClock(int deadline);
    void stepAt(uint64_t ms, bool audio, uint64_t lag = 0);
    uint64_t nextMmsDelay() const;
    void configureView(bool moveOrigin, int x);
    bool overdue(int deadline) const;
    void deliverDisplay(int due, bool showFrame, bool reset, bool dropLate);
    void completeDisplay();
    bool scheduleDisplay(int deadline, bool display, bool restart, bool conditional = false);

    // Interpreter (scenario.cpp)
    double syncPhase(double phase);
    int number();
    bool take(char c);
    int variable();
    int channelBit(int channel) const;
    int activeChannels(bool finiteOnly = false) const;
    void stopChannels(int mask);
    bool resolveMmsJump(std::size_t target, bool call);
    bool finishMmsLoop();
    int operand();
    bool comparison() const;
    bool condition();
    void skipBlock();
    void spaces();
    int argument(int fallback = 0);
    bool literalColor() const;
    bool countdownDelay();
    std::size_t labelPosition(std::string_view label) const;
    void pressWaitingKey(WPARAM key);
    int keyJump(int value, std::size_t at);
    void step(bool audio);
};
