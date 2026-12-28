#pragma once
// How long the graphics chip really spent drawing a frame, measured on the chip itself
// (an OpenGL timer query), without ever waiting for it: the answer for a frame is
// picked up a few frames later, when the chip has it ready.
//
// The Player uses it for dynamic resolution and Auto quality (GraphicsSettings): when a
// game is slow it tells "the drawing is too much" (draw fewer pixels) apart from "the
// game's own work is too much" (scripts, physics: lower graphics wouldn't help).
//
// Computers only (OpenGL 3.3+ always has timer queries). On phones and the web Player
// lastMs() stays -1 (unknown) and those keep the old behaviour.
class GpuTimer {
public:
    ~GpuTimer();
    void begin();     // before drawing the frame...
    void end();       // ...and after it
    float lastMs() const { return m_last; }   // the newest answer, -1 = none yet / can't tell
private:
    void collect();   // picks up answers that are ready (never waits)
    static constexpr int kSlots = 4;
    unsigned m_q[kSlots] = {};
    bool m_pending[kSlots] = {};
    int  m_at = 0;
    bool m_running = false, m_made = false;
    float m_last = -1.0f;
};
