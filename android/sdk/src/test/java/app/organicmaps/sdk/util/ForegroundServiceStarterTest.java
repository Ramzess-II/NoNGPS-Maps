package app.organicmaps.sdk.util;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.app.Service;
import android.content.ComponentName;
import android.content.ContextWrapper;
import android.content.Intent;
import org.junit.Test;

public class ForegroundServiceStarterTest
{
  private static class FakeContext extends ContextWrapper
  {
    private boolean mRefuseStart;
    private int mStops;

    FakeContext()
    {
      super(null);
    }

    @Override
    public ComponentName startForegroundService(Intent service)
    {
      return startService(service);
    }

    // ContextCompat calls it for the SDK_INT of unit tests, 0.
    @Override
    public ComponentName startService(Intent service)
    {
      if (mRefuseStart)
        throw new IllegalStateException();
      return null;
    }

    @Override
    public boolean stopService(Intent service)
    {
      ++mStops;
      return true;
    }
  }

  private final FakeContext mContext = new FakeContext();
  private final ForegroundServiceStarter mStarter = new ForegroundServiceStarter(Service.class);

  @Test
  public void stopsRunningServiceAtOnce()
  {
    mStarter.start(mContext);
    assertTrue(mStarter.onStarted());
    mStarter.stop(mContext);
    assertEquals(1, mContext.mStops);
  }

  @Test
  public void stopWaitsForStartingService()
  {
    mStarter.start(mContext);
    mStarter.stop(mContext);
    assertEquals(0, mContext.mStops);
    assertFalse(mStarter.onStarted());
    // The next start is not affected.
    mStarter.start(mContext);
    assertTrue(mStarter.onStarted());
  }

  @Test
  public void stopWaitsForRepeatedStart()
  {
    mStarter.start(mContext);
    assertTrue(mStarter.onStarted());
    mStarter.start(mContext);
    mStarter.stop(mContext);
    assertEquals(0, mContext.mStops);
    assertFalse(mStarter.onStarted());
  }

  @Test
  public void startAfterStopKeepsService()
  {
    mStarter.start(mContext);
    mStarter.stop(mContext);
    mStarter.start(mContext);
    assertTrue(mStarter.onStarted());
  }

  @Test
  public void refusedStartIsNotWaitedFor()
  {
    mContext.mRefuseStart = true;
    assertThrows(IllegalStateException.class, () -> mStarter.start(mContext));
    mStarter.stop(mContext);
    assertEquals(1, mContext.mStops);
  }
}
