#include "GpuTimer.h"
#include "GL.h"

#if !defined(GB_GLES) && !defined(GB_IOS) && !defined(__EMSCRIPTEN__)
#define GB_GPU_TIMER 1
#endif

GpuTimer::~GpuTimer() {
#ifdef GB_GPU_TIMER
    if (m_made) glDeleteQueries(kSlots, m_q);
#endif
}

void GpuTimer::collect() {
#ifdef GB_GPU_TIMER
    for (int k = 1; k <= kSlots; ++k) {   // oldest first
        const int i = (m_at + k) % kSlots;
        if (!m_pending[i]) continue;
        GLint ready = 0;
        glGetQueryObjectiv(m_q[i], GL_QUERY_RESULT_AVAILABLE, &ready);
        if (!ready) continue;
        GLuint64 ns = 0;
        glGetQueryObjectui64v(m_q[i], GL_QUERY_RESULT, &ns);
        m_pending[i] = false;
        m_last = (float)((double)ns / 1.0e6);
    }
#endif
}

void GpuTimer::begin() {
#ifdef GB_GPU_TIMER
    if (m_running) return;
    if (!m_made) {
        if (!glGenQueries) return;   // (GLEW didn't find it: no timing)
        glGenQueries(kSlots, m_q);
        m_made = true;
    }
    collect();
    if (m_pending[m_at]) return;   // the chip is still busy with an old one: skip timing this frame
    glBeginQuery(GL_TIME_ELAPSED, m_q[m_at]);
    m_running = true;
#endif
}

void GpuTimer::end() {
#ifdef GB_GPU_TIMER
    if (!m_running) return;
    glEndQuery(GL_TIME_ELAPSED);
    m_running = false;
    m_pending[m_at] = true;
    m_at = (m_at + 1) % kSlots;
#endif
}
