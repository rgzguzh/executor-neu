#pragma once

namespace overlay {

struct TouchPoint {
    int fingerId;
    float x;  // screen pixels, top-left origin
    float y;
    int phase;  // matches UnityEngine.TouchPhase
};

// Called from the eglSwapBuffers hook, on the GL thread, with a current context.
void Frame(int width, int height);

// Called from the game tick (Unity main thread) once per frame.
void PublishTouches(const TouchPoint* points, int count);

// Current framebuffer height in pixels (0 before the first frame).
int Height();

}  // namespace overlay
