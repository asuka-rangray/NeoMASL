#include "movie.h"
#include "../Audio/audio.h"
#include "play_options.h"
#include <cmath>
#include <tuple>

using namespace std;

double Movie::syncPhase(double phase)
{
    if (!syncSequence || waitingAudio || waitingKey)
        return phase;
    for (const auto &v : sound.voices)
    {
        if (v.sequence != syncSequence || !v.playing())
            continue;
        MMTIME pos{};
        pos.wType = TIME_SAMPLES;
        if (waveOutGetPosition(v.dev, &pos, sizeof(pos)) != MMSYSERR_NOERROR || pos.wType != TIME_SAMPLES ||
            !pos.u.sample || pos.u.sample > v.samples.size())
            return phase;
        // A stalled or coarse device cursor must never hold up the scenario.
        if (pos.u.sample <= lastPosition)
            return phase;
        lastPosition = pos.u.sample;
        double target = double(pos.u.sample) * hz / v.openedRate - elapsedAudioTicks;
        // Allow device reporting jitter. Correct drift by at most one tick per update.
        if (abs(target - phase) > 1.0)
            return max(0.0, phase + clamp(target - phase, -1.0, 1.0));
    }
    return phase;
}

int Movie::number()
{
    int n = 0;
    while (pc < script.size() && isdigit((unsigned char)script[pc]))
        n = min(100000, n * 10 + script[pc++] - 48);
    return n;
}

bool Movie::take(char c)
{
    if (pc < script.size() && script[pc] == c)
    {
        ++pc;
        return true;
    }
    return false;
}

int Movie::variable()
{
    int indirect = 0;
    while (take('@'))
        ++indirect;
    if (mm11 && indirect > 1)
        throw "invalid MMS register indirection";
    int id = 0;
    if (pc < script.size() && script[pc] >= 'a' && script[pc] <= 'f')
    {
        id = (script[pc++] - 'a' + 10) * 16;
        id += number() & 15;
    }
    else
        id = number();
    const int mask = kit ? 255 : mm11 ? 1023 : int(vars.size()) - 1;
    id &= mask;
    while (indirect-- > 0)
    {
        // Direct MSL registers retain their 8-bit addressing. Extended tables
        // addressed via @@ must not wrap a write at 256 onto the index register.
        const int target = vars[id];
        id = kit && unsigned(target) < vars.size() ? target : target & mask;
    }
    return id;
}

// MSL uses channel bits for P, PWT and PST (e.g. channel 7 -> 128 in BMWJ23).
// A source without an explicit channel belongs to the default group, bit zero.
int Movie::channelBit(int channel) const
{
    return channel < 0 || (mms && !mm11) ? 1 : 1 << (channel & 7);
}

int Movie::activeChannels(bool finiteOnly) const
{
    const bool singleGroup = mms && !mm11;
    int mask = 0;
    for (auto &source : sound.voices)
    {
        if (!singleGroup && finiteOnly && source.looping())
            continue;
        const bool live = mms ? source.playingMms() : source.playingMsl(stepNumber, hz);
        if (live)
            mask |= channelBit(source.channel);
    }
    return mask;
}

void Movie::stopChannels(int mask)
{
    for (auto &source : sound.voices)
    {
        if (mms && !mm11)
            source.stop();
        else if (channelBit(source.channel) & mask)
            source.resetBuffer();
    }
}

// Rebuild the loop context for a jump. A counted loop cannot be
// entered from outside because there is no initialized repeat count.
bool Movie::resolveMmsJump(size_t target, bool call)
{
    vector<size_t> path;
    for (size_t i = scriptEntry; i < target; ++i)
    {
        if (script[i] == '[')
            path.push_back(i);
        else if (script[i] == ']' && !path.empty())
            path.pop_back();
    }
    size_t depth = call ? loops.size() : calls.empty() ? 0 : calls.back().second;
    if (depth > loops.size() || depth + path.size() > 64)
        return false;
    auto next = loops;
    next.resize(depth);
    for (auto at : path)
    {
        size_t index = next.size();
        if (index < loops.size() && (loops[index].start == at || loops[index].start == at + 1 ||
                                     (loops[index].remaining > 0 && loops[index].opening == at)))
        {
            next.push_back(loops[index]);
            continue;
        }
        char head = script[at + 1];
        if (head == 'l')
            return false;
        bool conditional = string_view("=!<>").find(head) != string_view::npos;
        next.push_back({at + !conditional, 0, conditional});
    }
    if (!call)
        loops.swap(next);
    return true;
}

bool Movie::finishMmsLoop()
{
    const size_t restart = loops.back().start;
    if (comparison())
    {
        if (condition())
        {
            pc = restart;
            return true;
        }
        loops.pop_back();
        return timedMms;
    }
    int &remaining = loops.back().remaining;
    const bool yield = remaining == 0;
    if (yield || remaining > 1)
    {
        if (!yield)
            --remaining;
        pc = restart;
    }
    else
        loops.pop_back();
    return yield;
}

int Movie::operand()
{
    if (pc + 1 < script.size() && script[pc] == '+' &&
        (script[pc + 1] == '@' || isdigit((unsigned char)script[pc + 1])))
        ++pc;
    if (pc + 1 < script.size() && script[pc] == 'r' &&
        (script[pc + 1] == '@' || isdigit((unsigned char)script[pc + 1])))
    {
        ++pc;
        int bound = take('@') ? max(0, vars[variable()]) : number();
        randomState = randomState * 1664525u + 1013904223u;
        return bound ? int((randomState >> 8) % bound) : 0;
    }
    if (pc < script.size() && script[pc] == 'o')
    {
        ++pc;
        bool numeric = take('2');
        size_t first = pc;
        while (pc < script.size() && script[pc] >= 'a' && script[pc] <= 'z')
            ++pc;
        if ((kit || mm11) && !numeric)
            return prefs.has(string_view(script).substr(first, pc - first));
        if (pc != first + 1)
            return 0;
        unsigned index = script[first] - 'a';
        return numeric ? prefs.values[index] : int(prefs.present[index]);
    }
    if (mm11 && take('f'))
    {
        switch (number())
        {
        case 0:
            return int(images.size());
        case 1:
            return int(sounds.size());
        case 2:
            return int(palettes.size());
        case 3:
        case 4:
        case 5:
        case 6:
            return 1;
        default:
            return 0;
        }
    }
    if (take('@'))
    {
        int64_t value = vars[variable()];
        if (!mm11)
            return int(value);
        auto literal = [&](char sign) {
            return pc + 1 < script.size() && isdigit((unsigned char)script[pc + 1]) && take(sign);
        };
        if (literal('*'))
            value *= number();
        if (literal('+'))
            value += number();
        return int16_t(value);
    }
    if (take('p'))
    {
        ++audioReads;
        return audioEnabled ? activeChannels() : 0;
    }
    if (take('k'))
    {
        ++keyReads;
        size_t first = pc;
        unsigned result = 0, bit = 1;
        // KSR and K2468 return a bit per queried key. The single-key aliases
        // are uppercase in the original script, unlike the literal letter keys.
        while (pc < script.size() && isalnum((unsigned char)script[pc]))
        {
            unsigned char code = script[pc];
            bool literal = 10 + pc < b.size() && b[10 + pc] == code && code >= 'a' && code <= 'z';
            ++pc;
            bool down = false;
            if ((kit || mm11) && !literal && code == 'f' && pc < script.size() && isdigit((unsigned char)script[pc]))
            {
                int function = number();
                down = function >= 1 && function <= 24 && heldKeys[VK_F1 + function - 1];
            }
            else if (!literal && code == 'b')
                down = backDown;
            else if (!literal && code == 'r')
                down = returnDown;
            else if (!literal && code == 'a')
                down = replaySpace || anyKey || spaceDown || backDown || returnDown;
            else if (!literal && code == 's')
                down = spaceDown || replaySpace;
            else if (!literal && code == 't')
                down = heldKeys[VK_TAB];
            else if (isdigit(code))
                down = heldKeys[code] || heldKeys[VK_NUMPAD0 + code - '0'];
            else
                down = heldKeys[toupper(code)];
            if (down)
                result |= bit;
            bit <<= 1;
        }
        lastKeySet.assign(script, first, min<size_t>(pc - first, 32));
        if (10 + pc <= b.size())
            lastKeySet.assign((const char *)b.data() + 10 + first, lastKeySet.size());
        return int(result);
    }
    if (take('t'))
    {
        ++clockReads;
        return tick;
    }
    bool negative = take('-');
    int v = number();
    return negative ? -v : v;
}

bool Movie::comparison() const
{
    return pc < script.size() && string_view("=!<>").find(script[pc]) != string_view::npos;
}

bool Movie::condition()
{
    if (!comparison())
        return false;
    char op = script[pc++];
    // The =>@ form compares a variable to a literal (one cue in the scroll loop).
    if (op == '=' && script.compare(pc, 2, ">@") == 0)
        ++pc;
    // A legacy selector spells "key equals 1" as =!kN,1. The color
    // switches described in the accompanying notes require equality.
    if (!mms && op == '=' && script.compare(pc, 2, "!k") == 0)
        ++pc;
    bool equal = take('=');
    spaces();
    const auto left = pc;
    int lhs = operand();
    spaces();
    if (!take(','))
        take('.');
    spaces();
    const auto right = pc;
    int rhs = operand();
    // MSL variables wrap at 16 bits, but the timer keeps advancing.
    // For equality polls such as {=t,@3 ...}, compare their bit patterns
    // across both 7FFFh and FFFFh. Keep literal waits and ordering intact.
    if (!mms && (op == '=' || op == '!') && left < script.size() && right < script.size() &&
        ((script[left] == 't' && script[right] == '@') || (script[left] == '@' && script[right] == 't')))
    {
        lhs = uint16_t(lhs);
        rhs = uint16_t(rhs);
    }
    if (op == '=')
        return lhs == rhs;
    if (op == '!')
        return lhs != rhs;
    return (equal && lhs == rhs) || (op == '<' ? lhs < rhs : lhs > rhs);
}

void Movie::skipBlock()
{
    int depth = 1;
    while (pc < script.size() && depth)
    {
        char ch = script[pc++];
        if (ch == '{')
            depth++;
        if (ch == '}')
            depth--;
        if (ch == ';')
        {
            auto end = script.find('\n', pc);
            pc = end == string::npos ? script.size() : end;
        }
    }
}

void Movie::spaces()
{
    while (take(' ') || take('\t'))
    {
    }
}

int Movie::argument(int fallback)
{
    if (!take(','))
        return fallback;
    spaces();
    return operand();
}

// A four-component register write can omit the underscore in G_URANAI.
// Only recognize a complete literal index,R,G,B in the 4-bit range.
// Leave the normal one/two-operand palette form and MMS grammar alone.
bool Movie::literalColor() const
{
    if (mms)
        return false;
    size_t at = pc;
    for (int k = 0; k < 4; ++k)
    {
        if (k && (at == script.size() || script[at++] != ','))
            return false;
        if (at >= script.size() || !isdigit((unsigned char)script[at]))
            return false;
        int value = 0;
        do
        {
            value = 10 * value + script[at++] - '0';
            if (value > 15)
                return false;
        } while (at < script.size() && isdigit((unsigned char)script[at]));
    }
    return at == script.size() || script[at] != ',';
}

// A pure countdown is a CPU delay in old scripts. It has no drawing or sound
// effects. Complete the assignment and give the last display one refresh.
bool Movie::countdownDelay()
{
    if (mms || script.compare(pc, 2, "!@") != 0)
        return false;
    size_t start = pc;
    pc += 2;
    if (pc >= script.size() || !isdigit((unsigned char)script[pc]))
    {
        pc = start;
        return false;
    }
    int id = number();
    bool ok = unsigned(id) < (kit ? 256u : vars.size()) && take(',') && take('0');
    spaces();
    ok = ok && take('-') && take('@') && pc < script.size() && isdigit((unsigned char)script[pc]) && number() == id &&
         take(',') && take('1');
    spaces();
    if (!ok || !take(']'))
    {
        pc = start;
        return false;
    }
    if (vars[id] == 0)
        return true;
    vars[id] = 0;
    frameYield = visible;
    return true;
}

size_t Movie::labelPosition(string_view label) const
{
    size_t pos = script.find(label);
    while (pos != string::npos && pos + label.size() < script.size() &&
           isdigit((unsigned char)script[pos + label.size()]))
        pos = script.find(label, pos + 1);
    return pos;
}

// An animated replay prompt uses a computed jump. The zero-key branch
// continues the animation, Space restarts and Return selects the exit.
void Movie::pressWaitingKey(WPARAM key)
{
    anyKey = true;
    // Palette cycling can span several timer ticks. Do not lose a short
    // keypress which was released before the next computed jump.
    if (!pollingReplay || pendingJumpKey)
        return;
    if (key == VK_SPACE)
        pendingJumpKey = lastKeySet == "SA" ? 3 : 1;
    else if (key == VK_RETURN || lastKeySet == "SA")
        pendingJumpKey = 2;
}

int Movie::keyJump(int value, size_t at)
{
    const bool any = lastKeySet == "SA";
    const size_t idle = labelPosition("#0"), exitLabel = labelPosition("#2");
    const bool menu = (any || lastKeySet == "SR") && idle < at && labelPosition(any ? "#3" : "#1") < idle &&
                      exitLabel != string::npos && exitLabel > at;
    if (!menu)
        return value;
    anyKey = false;
    if (pendingJumpKey)
    {
        value = pendingJumpKey;
        pendingJumpKey = 0;
    }
    if (value == 0 && autoLoop && (!audioEnabled || !(mms ? sound.busy(255) : activeChannels(true))))
    {
        if (!jumpWaitStart)
            jumpWaitStart = stepNumber;
        if (stepNumber - jumpWaitStart >= hz)
        {
            replaySpace = true;
            value = any ? 3 : 1; // Space is also an "any key" press.
        }
    }
    else
        jumpWaitStart = 0;
    pollingReplay = waitingKey = value == 0;
    if (!pollingReplay)
        jumpWaitStart = 0;
    return value;
}

void Movie::step(bool audio)
{
    frameYield = replaySpace = false;
    if (syncSequence)
        ++elapsedAudioTicks;
    ++stepNumber;
    if (finished || ++tick < wait)
        return;
    audioEnabled = audio;
    waitingKey = pollingReplay;
    waitingAudio = false;
    completeDisplay();
    bool crowded = drawLimitLastStep;
    drawLimitLastStep = false;
    size_t jumpPc = string::npos;
    uint64_t lastKeys = keyReads, lastClock = clockReads, lastAudio = audioReads;
    int budget = 4096, draws = 0;
    unsigned randomRetries = 4095;
    bool timedDraw = false, timedPage = false;
    array<pair<int, int>, 8> issued{};
    int issuedCount = 0;
    while (pc < script.size() && budget--)
    {
        while (pc < script.size() && (isspace((unsigned char)script[pc]) || script[pc] == ':'))
            ++pc;
        if (pc >= script.size())
            break;
        size_t begin = pc;
        char c = script[pc++];
        if (c == '\\')
        {
            if (kit)
                tone = pc < script.size() && isdigit((unsigned char)script[pc]) ? clamp(number(), 0, 100) : 0;
            break;
        }
        if (c == ';')
        {
            pc = script.find('\n', pc);
            if (pc == string::npos)
                break;
            continue;
        }
        if (c == '{')
        {
            if (comparison() && !condition())
            {
                skipBlock();
                while (pc < script.size() && isspace((unsigned char)script[pc]))
                    ++pc;
                if (script.compare(pc, 4, "else") == 0)
                {
                    pc += 4;
                    while (pc < script.size() && isspace((unsigned char)script[pc]))
                        ++pc;
                    auto body = string_view(script).substr(pc);
                    bool optionGuard = body.starts_with("{=o") || body.starts_with("{!o");
                    // Older MMS evaluates the next brace as a new conditional.
                    if (mm11 || (!mms && !optionGuard))
                        take('{');
                }
            }
            continue;
        }
        if (c == '[' && mms)
        {
            const size_t closing = script.find_first_not_of(" \t\r\n", pc);
            if (closing < script.size() && script[closing] == ']')
                pc = closing;
        }
        if (c == '[' && take(']'))
        {
            replaySpace = false;
            bool keyTest = comparison() && pc + 1 < script.size() && script[pc + 1] == 'k';
            // Resume input-gated loops after the audio and a final frame hold.
            const bool replayLoop = !loops.empty() && !loops.back().conditional && !loops.back().remaining;
            auto replayPrompt = [&]() {
                // Keep literal letter keys (ka, ks) distinct from the kA and kS aliases.
                if (b.size() < 10 + script.size())
                    return false;
                auto src = string_view((const char *)b.data() + 10, script.size()).substr(pc);
                if (src.size() < 5 || src[0] != '=' || (src[1] != 'K' && src[1] != 'k'))
                    return false;
                auto test = src.substr(2);
                size_t length = (test.starts_with("S,0") || test.starts_with("A,0"))     ? 3
                                : (test.starts_with("SR,0") || test.starts_with("RS,0")) ? 4
                                                                                         : 0;
                if (!length)
                    return false;
                if (replayLoop)
                    return true;
                // Also recognize an immediate, unconditional jump to an earlier label.
                if (mms)
                    return false;
                size_t at = script.find_first_not_of(" \t\r\n", pc + 2 + length);
                if (at == string::npos || script[at] != 'j')
                    return false;
                at = script.find_first_not_of(" \t", at + 1);
                if (at == string::npos || !isdigit((unsigned char)script[at]))
                    return false;
                auto end = script.find_first_not_of("0123456789", at);
                auto label = "#" + script.substr(at, end - at);
                size_t target = script.find(label);
                return target < begin && !isdigit((unsigned char)script[target + label.size()]);
            };
            if (keyTest && autoLoop && replayPrompt() && (!audio || !(mms ? sound.busy(255) : activeChannels(true))))
            {
                if (timedMms)
                {
                    if (autoSinceMs == UINT64_MAX)
                        autoSinceMs = nowMs;
                    replaySpace = nowMs - autoSinceMs >= 1000;
                }
                else
                    replaySpace = ++keyWaitTicks >= hz;
            }
            else
                autoSinceMs = UINT64_MAX;
            const size_t predicate = pc;
            const auto seed = randomState;
            const auto reads = tuple{keyReads, clockReads, audioReads};
            bool repeat = condition();
            // Pure random predicates can change without any external event.
            // Share the extra work across all empty loops in this tick.
            if (kit && seed != randomState && reads == tuple{keyReads, clockReads, audioReads})
            {
                while (repeat && randomRetries)
                {
                    --randomRetries;
                    pc = predicate;
                    repeat = condition();
                }
            }
            if (keyTest)
            {
                anyKey = false;
                if (!repeat)
                {
                    keyWaitTicks = 0;
                    autoSinceMs = UINT64_MAX;
                }
            }
            if (repeat)
            {
                waitingKey = keyTest;
                pc = begin;
                return;
            }
            if (timedMms && !replaySpace)
                return;
            continue;
        }
        if (c == '[')
        {
            if (loops.size() >= 64)
                break;
            if (countdownDelay())
            {
                if (frameYield)
                    return;
                continue;
            }
            if (comparison())
            {
                bool timed = script.compare(pc, 3, "<t,") == 0 || script.compare(pc, 4, "<=t,") == 0;
                bool idleCue = !mm11 && script.compare(pc, 4, "=p,0") == 0;
                auto keyboard = keyReads, pcm = audioReads, clock = clockReads;
                if (condition())
                {
                    // A condition with an empty body is a wait, not a busy loop.
                    auto body = script.find_first_not_of(" \r\t\n", pc);
                    if ((keyReads != keyboard || audioReads != pcm || clockReads != clock) && body < script.size() &&
                        script[body] == ']')
                    {
                        waitingKey = keyReads != keyboard;
                        waitingAudio = audioReads != pcm;
                        pc = begin;
                        return;
                    }
                    // A start-if-idle cue must not retrigger even if no device is available.
                    if (idleCue)
                        loops.push_back({pc, 1});
                    else
                        loops.push_back({begin, 0, true, timed, stepNumber, keyReads, keyReads != keyboard});
                }
                else
                {
                    int depth = 1;
                    while (pc < script.size() && depth)
                    {
                        char ch = script[pc++];
                        if (ch == '[')
                            ++depth;
                        if (ch == ']')
                            --depth;
                        if (ch == ';')
                        {
                            auto e = script.find('\n', pc);
                            pc = e == string::npos ? script.size() : e;
                        }
                    }
                }
                continue;
            }
            bool counted = mms && take('l');
            int repeat = 0;
            if (counted && mm11)
            {
                repeat = operand();
                if (repeat <= 0)
                {
                    int depth = 1;
                    while (pc < script.size() && depth)
                    {
                        char ch = script[pc++];
                        depth += (ch == '[') - (ch == ']');
                    }
                    continue;
                }
            }
            else if (pc < script.size() &&
                     string_view(kit ? "0123456789" : "0123456789@r").find(script[pc]) != string_view::npos)
                repeat = operand();
            if (!mms && repeat > 0)
            {
                auto end = script.find_first_not_of(" \t\r\n", pc);
                if (end < script.size() && script[end] == ']')
                {
                    pc = end + 1;
                    if (visible && repeat >= 256)
                    {
                        frameYield = true;
                        return;
                    }
                    continue;
                }
            }
            loops.push_back(
                {pc, repeat, false, false, stepNumber, keyReads, false, clockReads, draws, issuedCount, begin});
            continue;
        }
        if (c == ']')
        {
            if (loops.empty())
                break;
            // A subroutine may close its caller's loop instead of using ret.
            // Discard those abandoned return addresses before the next pass.
            while (!calls.empty() && calls.back().second >= loops.size())
                calls.pop_back();
            auto &loop = loops.back();
            if (loop.conditional)
            {
                pc = loop.start;
                bool present = loop.timed;
                bool keyboard = loop.keyboard && loop.pass == stepNumber;
                loops.pop_back();
                if (keyboard && !draws)
                {
                    waitingKey = true;
                    return;
                }
                if (present || keyboard)
                {
                    // Re-evaluate the deadline on the next tick, after presenting this iteration.
                    frameYield = true;
                    return;
                }
                continue;
            }
            if (mms)
            {
                if (finishMmsLoop())
                    return;
                continue;
            }
            auto clock = clockReads;
            bool again = comparison() ? condition() : (loop.remaining == 0 || --loop.remaining > 0);
            if (again)
            {
                pc = loop.start;
                // Polling a choice of keys without a time command must return to
                // the message loop. Don't burn the 4096-command guard on a single wait.
                bool idleIteration = !mms && loop.remaining == 0 && loop.pass == stepNumber &&
                                     loop.drawsAtStart == draws && loop.cuesAtStart == issuedCount;
                bool idleClock = idleIteration && loop.firstClockRead != clockReads;
                bool poll = idleIteration && loop.firstKeyRead != keyReads;
                bool timedFrame =
                    !mms && loop.remaining == 0 && loop.firstClockRead != clockReads && (draws || timedPage) && visible;
                loop.pass = stepNumber;
                loop.firstKeyRead = keyReads;
                loop.firstClockRead = clockReads;
                loop.drawsAtStart = draws;
                loop.cuesAtStart = issuedCount;
                // A combined key and time poll must still reach its timeout.
                if (idleClock)
                    return;
                if (poll)
                {
                    waitingKey = true;
                    return;
                }
                if (timedFrame)
                {
                    loop.timed = true;
                    frameYield = true;
                    return;
                }
            }
            else
                loops.pop_back();
            if (again && clock != clockReads)
                return;
            continue;
        }
        if (string_view("=+-^*/%&|").find(c) != string_view::npos && take('@'))
        {
            auto &v = vars[variable()];
            spaces();
            if (!take(','))
                take('.');
            spaces();
            int val = operand();
            switch (c)
            {
            case '=':
                v = val;
                break;
            case '+':
                v += val;
                break;
            case '-':
                v -= val;
                break;
            case '^':
                v ^= val;
                break;
            case '*':
                v = int(int64_t(v) * val & 65535);
                break;
            case '/':
                if (val)
                    v /= val;
                break;
            case '%':
                if (val)
                    v %= val;
                break;
            case '&':
                v &= val;
                break;
            case '|':
                v |= val;
                break;
            }
            v = int16_t(v);
            continue;
        }
        if (c < 'a' || c > 'z')
            continue;
        while (pc < script.size() && script[pc] >= 'a' && script[pc] <= 'z')
            ++pc;
        string_view cmd = string_view(script).substr(begin, pc - begin);
        if (mm11 && 10 + pc <= b.size())
        {
            // Letter-prefixed parameters follow the lower-case command without a separator.
            size_t split = begin;
            while (split < pc && b[10 + split] >= 'a' && b[10 + split] <= 'z')
                ++split;
            if (split > begin && split < pc && string_view("RFKOPT").find(b[10 + split]) != string_view::npos)
            {
                cmd = cmd.substr(0, split - begin);
                pc = split;
            }
        }
        bool conditionalDisplay = mm11 && cmd == "cdisp";
        bool repeatSound = mm11 && cmd == "pcml";
        if (repeatSound)
            cmd = "pcm";
        if (mms && cmd == "cdisp")
            cmd = "disp";
        if (mms && cmd == "jmp")
            cmd = "j";
        if (!mms && cmd == "gcls")
            cmd = "cls";
        // Compatibility spellings in MSL conversions. Keep source bytes and
        // instruction offsets intact. Do not extend the MMS grammar.
        if (!mms && pc < script.size() && isdigit((unsigned char)script[pc]))
        {
            if (cmd == "pcmp")
                cmd = "pcm";
            else if (cmd == "ptw")
                cmd = "pwt";
            else if (cmd == "tcp" && 10 + pc <= b.size() && b[10 + pc - 1] == 'P')
                cmd = "tc";
        }
        // In a double-buffered sequence the write page can be spelled
        // @w@N next to pw@N. A lone w remains unrecognized.
        if (!mms && cmd == "w" && begin && script[begin - 1] == '@' && pc < script.size() && script[pc] == '@')
            cmd = "pw";
        // A page-1 preload followed by p20 and timed draws otherwise loses
        // every intervening frame. Interpret this isolated form as pw0.
        if (!mms && cmd == "p" && write == 1 && show == 0 && script.compare(pc, 2, "20") == 0 &&
            pc + 2 < script.size() && isspace((unsigned char)script[pc + 2]))
        {
            auto next = script.find_first_not_of(" \r\n\t", pc + 2);
            if (next != string::npos && script[next] == 'd')
            {
                cmd = "pw";
                ++pc;
            }
        }
        if (!mms && cmd.starts_with("jk"))
        {
            // j accepts an operand without whitespace. Keep the original
            // spelling of the key mask for the operand parser.
            cmd = "j";
            pc = begin + 1;
        }
        if (cmd == "pcmr" && pc < script.size() && isdigit((unsigned char)script[pc]))
        {
            cmd = "pcm";
            --pc; // pcm rN, random source
        }
        // MSL copies all four planes before applying a delta to the other page.
        if (!mms &&
            ((cmd == "o" && script.compare(pc, 2, "2u") == 0) || (cmd == "u" && script.compare(pc, 2, "2o") == 0)))
        {
            int source = cmd == "u" ? 1 : 0;
            pages[1 - source] = pages[source];
            pc += 2;
            continue;
        }
        if (cmd == "else")
        {
            while (pc < script.size() && isspace((unsigned char)script[pc]))
                ++pc;
            if (take('{'))
                skipBlock();
            continue;
        }
        if (cmd == "ret")
        {
            if (calls.empty())
                break;
            auto [target, depth] = calls.back();
            calls.pop_back();
            if (loops.size() > depth)
                loops.resize(depth);
            pc = target;
            continue;
        }
        if (cmd == "pal" && (take('_') || literalColor()))
        {
            int index = operand();
            int color = 0;
            for (int k = 0; k < 3; ++k)
            {
                if (!take(','))
                    break;
                while (take(' '))
                {
                }
                color = (color << 8) | (17 * clamp(operand(), 0, 15));
            }
            if (index >= 0 && index < 16)
                overrides[index] = color;
            continue;
        }
        if (cmd == "box" || cmd == "move" || cmd == "out" || cmd == "d" || cmd == "roll" || cmd == "pcm" ||
            cmd == "rate" || cmd == "call" || cmd == "j" || cmd == "pal" || cmd == "m" || cmd == "count" ||
            cmd == "pwt" || cmd == "pst" || cmd == "pd" || cmd == "pw" || cmd == "tone" || cmd == "line" ||
            cmd == "mask")
            spaces();
        if ((cmd == "j" || cmd == "call") && comparison())
        {
            bool jump = condition();
            spaces();
            if (take(','))
                spaces();
            if (!jump)
            {
                operand();
                continue;
            }
        }
        if (cmd == "rate")
            take('(');
        const bool variableTime = cmd == "t" && !mms && pc < script.size() && script[pc] == '@';
        const bool computedKey = !mms && cmd == "j" && pc < script.size() && script[pc] == 'k';
        // Both roll,@1,0 and roll@1,0 occur. The optional leading comma
        // separates the command from its address, not two different addresses.
        const bool scrolling = !mms && cmd == "roll";
        if (scrolling && take(','))
            spaces();
        const bool negativeAddress = scrolling && script.compare(pc, 2, "-@") == 0;
        if (negativeAddress)
            ++pc;
        int raw = operand();
        if (mms && (cmd == "count" || cmd == "rate") && take('*'))
            raw = int(clamp<int64_t>(int64_t(raw) * operand(), 0, 100000));
        if (negativeAddress)
            raw = -raw;
        int n = max(0, computedKey ? keyJump(raw, begin) : raw);
        if (variableTime && tick >= 16384)
        {
            // A 16-bit absolute deadline near the current clock may cross 7FFFh.
            // Resolve it in the current epoch, preserving already overdue waits.
            int delta = int16_t(uint16_t(raw) - uint16_t(tick));
            n = int(clamp<int64_t>(int64_t(tick) + delta, 0, INT_MAX - 1));
        }
        if (mm11 && cmd == "readpara")
        {
            if (unsigned(raw) < 1024)
                vars[raw] = lastParameter;
        }
        else if (cmd == "pw")
            write = n & 1;
        else if (cmd == "pd")
        {
            if (!mms && visible && !loops.empty() && (deferredPage || loops.back().timed || (draws && show != (n & 1))))
            {
                // An untimed page-flip animation can otherwise exhaust all
                // its visible frames before the message loop gets to paint.
                if (timedPage)
                {
                    pc = begin;
                    frameYield = deferredPage = true;
                    return;
                }
                timedPage = true;
                deferredPage = false;
            }
            show = n & 1;
        }
        else if (cmd == "j" || cmd == "call")
        {
            string label = "#" + to_string(n);
            size_t target = labelPosition(label);
            if (target != string::npos)
            {
                if (mm11 && !resolveMmsJump(target, cmd == "call"))
                    continue;
                if (cmd == "call")
                {
                    if (calls.size() >= 64)
                        break;
                    calls.emplace_back(pc, loops.size());
                }
                else if (!mm11)
                {
                    // A backward jump out of a key polling loop starts a fresh replay.
                    size_t depth = calls.empty() ? 0 : calls.back().second;
                    while (loops.size() > depth && target < loops.back().start)
                        loops.pop_back();
                    // A forward MSL jump can leave several nested loops.
                    // Ignore complete loops and comments between j and its label.
                    // Never discard a calling routine's saved loop frames.
                    if (!mms && target > pc && loops.size() > depth)
                    {
                        size_t nested = 0;
                        for (size_t i = pc; i < target && loops.size() > depth; ++i)
                        {
                            if (script[i] == ';')
                            {
                                i = script.find('\n', i);
                                if (i == string::npos)
                                    break;
                            }
                            else if (script[i] == '[')
                                ++nested;
                            else if (script[i] == ']')
                            {
                                if (nested)
                                    --nested;
                                else
                                    loops.pop_back();
                            }
                        }
                    }
                }
                pc = target + label.size();
                if (cmd == "j" && target < begin)
                {
                    // A backward jump that just polled a key, PCM state or clock
                    // can only make progress on a new input / timer sample.
                    if (jumpPc == begin && (keyReads != lastKeys || clockReads != lastClock || audioReads != lastAudio))
                    {
                        waitingKey = keyReads != lastKeys && clockReads == lastClock && audioReads == lastAudio;
                        waitingAudio = audioReads != lastAudio && clockReads == lastClock;
                        return;
                    }
                    jumpPc = begin;
                    lastKeys = keyReads;
                    lastClock = clockReads;
                    lastAudio = audioReads;
                }
            }
        }
        else if (cmd == "d")
        {
            // Preserve consecutive visible frames in clock-limited benchmark loops.
            if (write == show && visible && !mms && !loops.empty() && loops.back().timed)
            {
                if (timedDraw)
                {
                    pc = begin;
                    frameYield = true;
                    return;
                }
                timedDraw = true;
            }
            int dx = argument(), dy = argument();
            if (raw >= 0)
                draw(n, dx + (mms ? 640 : 80) * dy);
            if (++draws >= 32)
            {
                drawLimitLastStep = true;
                return;
            }
        }
        else if (mm11 && cmd == "orm")
            mmsBlock(raw, argument(), false, true);
        else if (mms && (cmd == "box" || cmd == "m"))
            mmsBlock(raw, argument(), cmd == "box");
        else if (cmd == "box" || cmd == "move")
            rectangle(cmd == "move", raw, argument());
        else if (cmd == "out")
        {
            // Emulate only the palette registers, never perform hardware I/O.
            int value = argument() & 255;
            if (n == 106 && (value == 2 || value == 3))
                color256 = value == 2;
            else if (n == 168)
                paletteRegister = value & (color256 ? 255 : 15);
            else if (n == 170 || n == 172 || n == 174)
            {
                if (color256)
                    value = (value & 15) * 17;
                int shift = n == 172 ? 16 : n == 170 ? 8 : 0;
                int &color = overrides[paletteRegister];
                if (color < 0)
                    color = 0;
                color = (color & ~(255 << shift)) | (value << shift);
            }
        }
        else if (cmd == "pal")
        {
            const int bank = mm11 ? argument() : 0;
            if (unsigned(raw) >= palettes.size() || (mm11 && unsigned(bank) > 1))
            {
                // Consume optional operands, leaving RGB overrides and intensity intact.
                if (!mm11)
                    argument();
                continue;
            }
            applyPalette(n, bank);
            // Omitted intensity ends the previous fade. SEGA uses half-range
            // colors and twenty 10% steps in both directions.
            if (!mms)
                tone = clamp(argument(100), 0, 200);
            else if (!mm11 && take(','))
                tone = clamp(operand(), 0, 100);
        }
        else if (scrolling)
        {
            // The GDC address counts 16-bit words. Normal scrolling wraps
            // at 400 rows. S32_M2 uses negative offsets into the full 32 KiB
            // plane. SEKO and LOVE explicitly scroll through 408 complete rows.
            int wrap = argument();
            displaySpan = wrap == 1 ? 32768 : wrap == 2 ? 408 * 80 : 400 * 80;
            displayStart = (2 * raw) % displaySpan;
            if (displayStart < 0)
                displayStart += displaySpan;
        }
        else if (!mms && cmd == "line" && (n == 2 || n == 4 || n == 200 || n == 400))
        {
            // Changing scan mode changes the readout, not the 32 KiB VRAM.
            doubleScan = n == 2 || n == 200;
            displayStart = 0;
            displaySpan = 32000;
        }
        else if (cmd == "count" && n >= 1000 && n <= 12000)
            hz = n / 100.0;
        else if (cmd == "gmode")
            mode = n;

        else if (cmd == "wmove" || cmd == "wsize")
            configureView(cmd == "wmove", raw);
        else if (mm11 && cmd == "tone")
        {
            gain = min(n, 256);
            blend = clamp(argument(), 0, 256);
            mixPalette();
        }
        else if (cmd == "tone")
            tone = min(n, 100);
        else if (cmd == "mask")
        {
            int y = argument();
            int right = argument(639);
            int bottom = argument(399);
            clip = {n, y, right, bottom};
        }
        else if (cmd == "cls")
        {
            pages[write].fill(0);
            if (mms)
                fill(indexed.begin(), indexed.end(), 0);
        }
        else if (cmd == "gon")
            visible = true;
        else if (cmd == "goff")
            visible = false;
        else if (cmd == "tc")
        {
            resetMmsClock(n);
            if (n > 0)
            {
                if (!mms && take('c'))
                    clearTimer = true;
                return;
            }
        }
        else if (cmd == "pcm")
        {
            int channel = take(',') ? operand() : -1;
            const bool loop = repeatSound || (!mms && take('.'));
            if (mm11)
            {
                channel = chooseMmsChannel(channel);
                if (channel < 0)
                    continue;
            }
            if (kit && channel >= 0)
                channel &= 7;
            if (kit && channel < 0)
            {
                int occupied = audio ? activeChannels() : 0;
                if (!audio)
                    for (int j = 0; j < issuedCount; ++j)
                        occupied |= channelBit(issued[j].second);
                for (int candidate = 0; candidate < 8; ++candidate)
                    if (!(occupied & (1 << candidate)))
                    {
                        channel = candidate;
                        break;
                    }
                if (channel < 0)
                    continue;
            }
            pair<int, int> identity = {n, channel};
            const bool inBenchmark = !loops.empty() && loops.back().timed;
            if (n < sounds.size() &&
                (mm11 || (issuedCount < int(issued.size()) && find(issued.begin(), issued.begin() + issuedCount,
                                                                   identity) == issued.begin() + issuedCount)))
            {
                bool active = false, queued = false;
                if (!mm11 && audio && (inBenchmark || timedDraw || crowded))
                    for (auto &v : sound.voices)
                        if (v.playing() && v.channel == channel && v.id == n)
                        {
                            active = true;
                            if (!mms && !loop && (inBenchmark || timedDraw))
                                queued = sound.queueRepeat(v, stepNumber, hz, rate);
                            break;
                        }
                if (active && !queued)
                    continue;
                if (!mm11)
                    issued[issuedCount] = identity;
                ++issuedCount;
                ++pcmStarts;
                if (audio && !queued)
                {
                    if (mm11)
                        stopChannels(1 << channel);
                    auto &voice = sound.play(b, sounds[n], rate, n, channel, mms ? 0 : stepNumber, hz, loop);
                    if (!mms && !loop && voice.playing() && voice.samples.size() >= 3ull * voice.openedRate)
                    {
                        syncSequence = voice.sequence;
                        elapsedAudioTicks = 0;
                        lastPosition = 0;
                    }
                }
            }
        }
        else if (cmd == "rate" && n >= 4000 && n <= 48000)
        {
            if (kit || mm11)
            {
                if (audio)
                    for (auto &v : sound.voices)
                        if (v.playing())
                            v.resetBuffer();
                syncSequence = 0;
                issuedCount = 0;
            }
            rate = n;
        }
        else if (cmd == "pst" && audio)
        {
            stopChannels(n);
            if (kit)
                issuedCount = 0;
        }
        else if (cmd == "pwt" && audio &&
                 (activeChannels(!kit && !mm11) & (mm11  ? n & 15
                                                   : mms ? 255
                                                   : kit ? n
                                                         : max(n, 1))))
        {
            waitingAudio = true;
            pc = begin;
            return;
        }
        else if (cmd == "t" || cmd == "disp")
        {
            if (scheduleDisplay(n, mms && cmd == "disp", take('c'), conditionalDisplay))
                return;
        }
    }
    if (budget >= 0)
    {
        finished = true;
        if (audio && (!mms || mm11))
            for (auto &v : sound.voices)
                if (v.looping())
                    v.resetBuffer();
    }
}
