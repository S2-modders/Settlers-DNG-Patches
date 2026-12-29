/*
 * Widescreen patch for The Settlers: 10th anniversary by zocker_160
 *
 * This source code is licensed under GPL-v3
 */
#pragma once

#include <windows.h>
#include <mmsystem.h>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

/*
 * Frame limiter which sleeps instead of busy waiting: a high resolution waitable timer
 * (Windows 10 1803+, Wine) covers most of the wait, only the last bit is spun for accuracy.
 * Without such a timer it falls back to a regular one with a 1ms system timer resolution.
 */
class FrameLimiter {
public:
    ~FrameLimiter() {
        if (timer)
            CloseHandle(timer);
        if (bTimePeriod)
            timeEndPeriod(1);
    }

    // fps <= 0 disables the limiter
    void setLimit(int fps) {
        this->fps = fps > 0 ? fps : 0;
    }

    void wait() {
        if (fps == 0)
            return;
        if (interval == 0)
            setup();

        LONGLONG now = qpc();

        // first frame, or a hitch longer than a whole frame: start over instead of
        // trying to catch up with a burst of unlimited frames
        if (next == 0 || now - next > interval) {
            next = now + interval;
            return;
        }

        if (now < next) {
            LONGLONG remaining = next - now;

            if (timer && remaining > spin) {
                LARGE_INTEGER due;
                due.QuadPart = -((remaining - spin) * 10000000 / freq); // relative, in 100ns
                if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
                    WaitForSingleObject(timer, INFINITE);
            }

            while (qpc() < next)
                YieldProcessor();
        }

        next += interval;
    }

private:
    int fps = 0;
    LONGLONG freq = 0;
    LONGLONG interval = 0;
    LONGLONG spin = 0;
    LONGLONG next = 0;
    HANDLE timer = nullptr;
    bool bTimePeriod = false;

    static LONGLONG qpc() {
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        return t.QuadPart;
    }

    void setup() {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        freq = f.QuadPart;
        interval = freq / fps;

        timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (timer) {
            spin = freq / 2000; // 0.5ms
        }
        else {
            timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
            bTimePeriod = timeBeginPeriod(1) == TIMERR_NOERROR;
            spin = freq / 500; // 2ms
        }
    }
};
