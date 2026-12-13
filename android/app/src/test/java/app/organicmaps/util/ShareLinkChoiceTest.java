package app.organicmaps.util;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import app.organicmaps.sdk.util.ShareLinkProvider;
import java.util.ArrayList;
import java.util.List;
import org.junit.Test;

public class ShareLinkChoiceTest
{
  @Test
  public void googleMapsIsFirstAndEveryProviderIsListedOnce()
  {
    final List<ShareLinkProvider> order = ShareLinkChoice.order();
    assertEquals(ShareLinkProvider.GOOGLE_MAPS, order.get(0));
    assertEquals(ShareLinkProvider.values().length, order.size());
    assertTrue(order.containsAll(List.of(ShareLinkProvider.values())));
  }

  @Test
  public void chosenProviderIsRememberedOnlyWhenAsked()
  {
    final List<ShareLinkProvider> stored = new ArrayList<>();

    assertEquals(ShareLinkProvider.APPLE_MAPS, ShareLinkChoice.choose(1, false, stored::add));
    assertTrue(stored.isEmpty());

    assertEquals(ShareLinkProvider.OPEN_STREET_MAP, ShareLinkChoice.choose(2, true, stored::add));
    assertEquals(List.of(ShareLinkProvider.OPEN_STREET_MAP), stored);
  }

  // The ordinal goes to the core: it must stay the order of share::LinkProvider.
  @Test
  public void ordinalsAreTheCoreOrder()
  {
    assertEquals(0, ShareLinkProvider.APPLE_MAPS.ordinal());
    assertEquals(1, ShareLinkProvider.GOOGLE_MAPS.ordinal());
    assertEquals(2, ShareLinkProvider.OPEN_STREET_MAP.ordinal());
  }

  // The values of the settings list (string-arrays.xml): -1 asks every time.
  @Test
  public void settingsValuesMapToProviders()
  {
    assertNull(ShareLinkProvider.fromInt(-1));
    assertNull(ShareLinkProvider.fromInt(3));
    assertEquals(ShareLinkProvider.APPLE_MAPS, ShareLinkProvider.fromInt(0));
    assertEquals(ShareLinkProvider.GOOGLE_MAPS, ShareLinkProvider.fromInt(1));
    assertEquals(ShareLinkProvider.OPEN_STREET_MAP, ShareLinkProvider.fromInt(2));
    assertEquals(-1, ShareLinkProvider.toInt(null));
    assertEquals(1, ShareLinkProvider.toInt(ShareLinkProvider.GOOGLE_MAPS));
  }
}
