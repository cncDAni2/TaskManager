#pragma once

// Work/rest cycles and the 20-20-20 reminder. "Automata pihenés" (UpdatePresence): time away is
// measured from when the user counts as inactive (2 minutes without input, or a locked session)
// until they return; when it covers the rest time, it was the rest, and a full work phase starts.

#include <string>

class IntervalTimer {
public:
    void Start(int workSeconds, int restSeconds, int repetitions, bool visionBreakEnabled);
    void Stop();
    void Pause();
    void Resume();
    void PauseForMeasurement();
    void ResumeFromMeasurement();
    void SetVisionBreakScreenActive(bool active);
    void SetVisionBreakEnabled(bool enabled);
    void SetUserActive(bool active);
    // Once a second, before Tick(). True when the user returned from a long enough absence
    // and a new work phase started (or the last rest ended the run). A timer paused by the user
    // is left alone, and so is work already waiting for the user (the rest ended while they were
    // away): it just starts. Starting, continuing or stepping the timer restarts the time away.
    bool UpdatePresence(bool active, bool autoRest);
    bool Tick();
    bool AdvancePhase();

    bool IsRunning() const;
    bool IsActive() const;
    bool IsPaused() const;
    bool IsAwaitingActivity() const;
    bool IsWorkPhase() const;
    int SecondsRemaining() const;
    bool IsVisionBreakActive() const;
    int CurrentRepetition() const;
    int RepetitionCount() const; // 0: no limit, it runs until stopped.
    bool IsLastRepetition() const;

private:
    bool running = false;
    bool paused = false;
    bool measurementPaused = false;
    bool awaitingActivity = false;
    bool userActive = true;
    bool workPhase = true;
    int workSeconds = 50 * 60;
    int restSeconds = 10 * 60;
    int repetitions = 8;
    int completedRepetitions = 0;
    int pausedSecondsRemaining = 0;
    unsigned long long phaseEndTick = 0;
    unsigned long long awaySince = 0;       // 0: the user is here.
    unsigned long long lastPresenceTick = 0; // Last UpdatePresence(); a long gap was sleep.
    bool visionBreakEnabled = false;
    bool visionBreakActive = false;
    bool visionBreakScreenActive = true;
    bool visionBreakClockPaused = false;
    bool visionBreakAwaitingInput = false;
    unsigned long visionBreakEndInputTick = 0;
    unsigned long long visionBreakPauseTick = 0;
    unsigned long long nextVisionBreakTick = 0;
    unsigned long long visionBreakEndTick = 0;

    unsigned long long Now() const;
    void UpdateVisionBreakClockPause();
    void RestartVisionBreakCycle(unsigned long long now);
    void RestartAway();
    void FinishRestWhileAway(unsigned long long now);
    bool AdvancePhaseAt(unsigned long long now, bool holdWorkUntilActive);
};

extern IntervalTimer g_intervalTimer;
std::wstring FormatTimerTime(int seconds);