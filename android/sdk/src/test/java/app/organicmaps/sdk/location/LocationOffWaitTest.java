package app.organicmaps.sdk.location;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import app.organicmaps.sdk.location.LocationHelper.LocationOffWait;
import org.junit.Test;

public class LocationOffWaitTest
{
  @Test
  public void startsBeforeTheUserIsAsked()
  {
    final LocationOffWait wait = new LocationOffWait();
    assertFalse(wait.blocksStart(false));
    assertFalse(wait.blocksStart(true));
  }

  @Test
  public void doesNotStartByItselfWhileTheServicesAreOff()
  {
    final LocationOffWait wait = new LocationOffWait();
    wait.onAskedToTurnOn();
    assertTrue(wait.blocksStart(false));
    assertTrue(wait.blocksStart(false));
  }

  @Test
  public void startsOnceTheServicesAreOn()
  {
    final LocationOffWait wait = new LocationOffWait();
    wait.onAskedToTurnOn();
    assertFalse(wait.blocksStart(true));
  }

  @Test
  public void startsWhenTheUserAsks_andWaitsAgainAfterTheNextAsk()
  {
    final LocationOffWait wait = new LocationOffWait();
    wait.onAskedToTurnOn();
    wait.onStartAllowed();
    assertFalse(wait.blocksStart(false));
    wait.onAskedToTurnOn();
    assertTrue(wait.blocksStart(false));
  }
}
