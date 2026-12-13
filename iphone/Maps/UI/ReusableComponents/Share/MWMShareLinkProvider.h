#import <Foundation/Foundation.h>

// The map whose link a shared place carries. The order is the one of share::LinkProvider (libs/map/share.hpp).
typedef NS_ENUM(NSUInteger, MWMShareLinkProvider) {
  MWMShareLinkProviderAppleMaps,
  MWMShareLinkProviderGoogleMaps,
  MWMShareLinkProviderOpenStreetMap,
} NS_SWIFT_NAME(ShareLinkProvider);
