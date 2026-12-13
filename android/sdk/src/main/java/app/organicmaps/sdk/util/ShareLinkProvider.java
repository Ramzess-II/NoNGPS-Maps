package app.organicmaps.sdk.util;

import androidx.annotation.Nullable;

// The map whose link a shared place carries. The order is the one of share::LinkProvider in libs/map/share.hpp:
// the ordinal goes to the core as an int.
public enum ShareLinkProvider
{
  APPLE_MAPS,
  GOOGLE_MAPS,
  OPEN_STREET_MAP;

  // The value of a settings list: -1 asks every time, else the ordinal.
  public static final int ASK = -1;

  @Nullable
  public static ShareLinkProvider fromInt(int value)
  {
    final ShareLinkProvider[] all = values();
    return value >= 0 && value < all.length ? all[value] : null;
  }

  public static int toInt(@Nullable ShareLinkProvider provider)
  {
    return provider == null ? ASK : provider.ordinal();
  }
}
