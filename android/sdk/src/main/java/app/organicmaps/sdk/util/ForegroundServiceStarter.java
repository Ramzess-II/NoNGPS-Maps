package app.organicmaps.sdk.util;

import android.content.Context;
import android.content.Intent;
import androidx.annotation.MainThread;
import androidx.annotation.NonNull;
import androidx.core.content.ContextCompat;

/**
 * Starts and stops a foreground service. Android crashes the app if a service started by startForegroundService() is
 * stopped before it calls startForeground(), so a stop that comes too early waits for the service to do it.
 */
@MainThread
public final class ForegroundServiceStarter
{
  @NonNull
  private final Class<?> mService;
  // startForegroundService() is called, and onStartCommand() has not answered it yet.
  private boolean mStarting;
  private boolean mStopWhenStarted;

  public ForegroundServiceStarter(@NonNull Class<?> service)
  {
    mService = service;
  }

  public void start(@NonNull Context context)
  {
    ContextCompat.startForegroundService(context, new Intent(context, mService));
    mStarting = true;
    mStopWhenStarted = false;
  }

  public void stop(@NonNull Context context)
  {
    if (mStarting)
      mStopWhenStarted = true;
    else
      context.stopService(new Intent(context, mService));
  }

  /**
   * To call from onStartCommand() after startForeground(), also when the system has refused it.
   *
   * @return false if the service was asked to stop while it was starting, and must stop now.
   */
  public boolean onStarted()
  {
    final boolean keepRunning = !mStopWhenStarted;
    mStarting = false;
    mStopWhenStarted = false;
    return keepRunning;
  }
}
