package com.universityradar.app;

import android.os.Build;
import android.os.PowerManager;
import android.view.Display;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import com.getcapacitor.BridgeActivity;

public class MainActivity extends BridgeActivity {
    // Cover the transition after finger-up, then let the idle radar downshift.
    private static final long SETTLE_MS = 500;
    private final Runnable restore = this::restoreFrameRate;
    private View activeView;
    private float previousRate;

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        if (Build.VERSION.SDK_INT >= 31 && bridge != null) {
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    if (activeView != null) activeView.removeCallbacks(restore);
                    else requestInteractiveRate(bridge.getWebView());
                    break;
                case MotionEvent.ACTION_UP:
                    if (activeView != null) activeView.postDelayed(restore, SETTLE_MS);
                    break;
                case MotionEvent.ACTION_CANCEL:
                    restoreFrameRate();
                    break;
            }
        }
        return super.dispatchTouchEvent(event);
    }

    private void requestInteractiveRate(View view) {
        if (view == null || getSystemService(PowerManager.class).isPowerSaveMode()) return;
        if (Build.VERSION.SDK_INT >= 35) {
            previousRate = view.getRequestedFrameRate();
            view.setRequestedFrameRate(View.REQUESTED_FRAME_RATE_CATEGORY_HIGH);
        } else if (Build.VERSION.SDK_INT >= 31 && view.getDisplay() != null) {
            // Only request rates this display can switch to without a blank frame.
            Display.Mode mode = view.getDisplay().getMode();
            float peak = mode.getRefreshRate();
            for (float rate : mode.getAlternativeRefreshRates()) peak = Math.max(peak, rate);
            WindowManager.LayoutParams attributes = getWindow().getAttributes();
            if (peak <= 60 || attributes.preferredDisplayModeId != 0) return;
            previousRate = attributes.preferredRefreshRate;
            attributes.preferredRefreshRate = peak;
            getWindow().setAttributes(attributes);
        } else {
            return;
        }
        activeView = view;
    }

    private void restoreFrameRate() {
        if (activeView == null) return;
        activeView.removeCallbacks(restore);
        if (Build.VERSION.SDK_INT >= 35) {
            activeView.setRequestedFrameRate(previousRate);
        } else {
            WindowManager.LayoutParams attributes = getWindow().getAttributes();
            attributes.preferredRefreshRate = previousRate;
            getWindow().setAttributes(attributes);
        }
        activeView = null;
    }

    @Override
    public void onPause() {
        restoreFrameRate();
        super.onPause();
    }
}
