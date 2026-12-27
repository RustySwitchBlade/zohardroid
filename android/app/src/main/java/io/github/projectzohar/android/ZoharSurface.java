package io.github.projectzohar.android;

import android.content.Context;
import android.view.SurfaceHolder;

import org.libsdl.app.SDLSurface;

/**
 * The surface the program draws on. When the player leaves, the system destroys it as soon as surfaceDestroyed has
 * returned. The platform library does not wait there for the native code, which may just be making the graphics device
 * for this surface: this class does (base/infra/platform/zp.cpp: zp_surface_hold), for a few seconds at most.
 */
class ZoharSurface extends SDLSurface {
    ZoharSurface(Context context) {
        super(context);
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        super.surfaceCreated(holder);
        nativeSurfaceHere();
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        nativeSurfaceGoing();
        super.surfaceDestroyed(holder);
    }

    private static native void nativeSurfaceHere();
    private static native void nativeSurfaceGoing();
}
