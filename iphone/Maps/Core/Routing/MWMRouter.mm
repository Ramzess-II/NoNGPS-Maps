#import "MWMRouter.h"
#import "MWMAlertViewController+CPP.h"
#import "MWMCoreRouterType.h"
#import "MWMFrameworkListener.h"
#import "MWMFrameworkObservers.h"
#import "MWMLocationHelpers.h"
#import "MWMLocationObserver.h"
#import "MWMMapViewControlsManager.h"
#import "MWMNavigationDashboardManager+Entity.h"
#import "MWMRoutePoint+CPP.h"
#import "MWMRoutingManager.h"
#import "MWMStorage+UI.h"
#import "MapsAppDelegate.h"
#import "SwiftBridge.h"

#include <CoreApi/ElevationProfileData+Core.h>
#include <CoreApi/Framework.h>
#include <CoreApi/RouteElevationPreviewData.h>
#include <CoreApi/StringUtils+Core.h>
#include <CoreApi/TrackInfo+Core.h>

#include "routing/routing_options.hpp"

#include "geometry/mercator.hpp"

#include "kml/type_utils.hpp"
#include "map/routing_mark.hpp"
#include "platform/local_country_file_utils.hpp"
#include "platform/localization.hpp"

using namespace routing;

@interface MWMRouter () <MWMLocationObserver, MWMFrameworkRouteBuilderObserver>

@property(nonatomic) uint32_t routeManagerTransactionId;
@property(nonatomic) BOOL canAutoAddLastLocation;
@property(nonatomic) BOOL isAPICall;
@property(nonatomic) BOOL isRestoreProcessCompleted;
@property(strong, nonatomic) MWMRoutingOptions * routingOptions;
// Above zero, a change is not made by the user of this phone: a route of the other phone, an arrival. It is not told
// to the other phone.
@property(nonatomic) NSInteger quietCount;
// A change is told to the other phone once the user's action is done: the state is read then, not in between.
@property(nonatomic) BOOL shareQueued;
// The other phone has started the navigation: this phone starts it when the route is built.
@property(nonatomic) BOOL startWhenBuilt;
// The route is the other phone's and the user has not changed it: giving it up is not told back.
@property(nonatomic) BOOL routeFromPeer;
// The last build ended with an error: like Android's BuildState.ERROR, it is cleared when a build starts.
@property(nonatomic) BOOL routeBuildFailed;

+ (MWMRouter *)router;
+ (void)startWhenBuilt;
+ (void)addPoint:(MWMRoutePoint *)point allowOptimization:(BOOL)allowOptimization;

@end

@implementation MWMRouter

+ (MWMRouter *)router
{
  static MWMRouter * router;
  static dispatch_once_t onceToken;
  dispatch_once(&onceToken, ^{ router = [[self alloc] initRouter]; });
  return router;
}

+ (BOOL)hasRouteAltitude
{
  switch ([self type])
  {
  case MWMRouterTypeVehicle:
  case MWMRouterTypePublicTransport:
  case MWMRouterTypeRuler: return NO;
  case MWMRouterTypePedestrian:
  case MWMRouterTypeBicycle: return GetFramework().GetRoutingManager().HasRouteAltitude();
  }
}

+ (RouteElevationPreviewData *)routeElevationProfileData
{
  if (![self hasRouteAltitude])
    return nil;

  ElevationInfo elevationInfo;
  if (!GetFramework().GetRoutingManager().GetRouteElevationInfo(elevationInfo))
    return nil;

  auto const altitudesInfo = elevationInfo.CalculateAltitudesInfo(ElevationInfo::kDefThresholdMWM);
  // A zero vertical range collapses the chart's Y-axis transforms, so suppress the misleading flat preview.
  if (altitudesInfo.m_maxAltitude == altitudesInfo.m_minAltitude)
    return nil;

  TrackStatistics trackStatistics;
  trackStatistics.m_ascent = altitudesInfo.GetTotalAscent();
  trackStatistics.m_descent = altitudesInfo.GetTotalDescent();
  trackStatistics.m_maxElevation = altitudesInfo.m_maxAltitude;
  trackStatistics.m_minElevation = altitudesInfo.m_minAltitude;

  TrackInfo * trackInfo = [[TrackInfo alloc] initWithTrackStatistics:trackStatistics];
  ElevationProfileData * profileData = [[ElevationProfileData alloc] initWithTrackId:kml::kInvalidTrackId
                                                                       elevationInfo:elevationInfo];
  return [[RouteElevationPreviewData alloc] initWithTrackInfo:trackInfo elevationInfo:profileData];
}

+ (void)setRouteElevationActivePointDistance:(double)distance
{
  auto & framework = GetFramework();
  if (framework.GetDrapeEngine() == nullptr)
    return;

  auto const point = framework.GetRoutingManager().GetRoutePointAtDistance(distance);
  if (!point)
    return;

  framework.GetDrapeEngine()->SelectObject(df::SelectionShape::ESelectedObject::OBJECT_TRACK, *point, FeatureID(),
                                           false /* isAnim */, false /* isGeometrySelectionAllowed */,
                                           true /* isSelectionShapeVisible */);
}

+ (void)resetRouteElevationActivePoint
{
  auto & framework = GetFramework();
  if (!framework.HasPlacePageInfo())
    framework.DeactivateMapSelectionCircle(false /* restoreViewport */);
}

+ (void)saveRouteAsTrack
{
  GetFramework().SaveRoute();
}

+ (void)startRouting
{
  [self start];
}

+ (void)stopRouting
{
  [self markRouteClosed];
  [self stop:YES];
}

+ (void)finishRouting
{
  [self quietly:^{ [self stop:YES]; }];
}

+ (BOOL)isRoutingActive
{
  return GetFramework().GetRoutingManager().IsRoutingActive();
}
+ (BOOL)isRouteBuilt
{
  return GetFramework().GetRoutingManager().IsRouteBuilt();
}
+ (BOOL)isRouteFinished
{
  return GetFramework().GetRoutingManager().IsRouteFinished();
}
+ (BOOL)isRouteRebuildingOnly
{
  return GetFramework().GetRoutingManager().IsRouteRebuildingOnly();
}
+ (BOOL)isOnRoute
{
  return GetFramework().GetRoutingManager().IsRoutingFollowing();
}
+ (BOOL)isRouteValid
{
  return GetFramework().GetRoutingManager().IsRouteValid();
}

+ (BOOL)isSpeedCamLimitExceeded
{
  return GetFramework().GetRoutingManager().IsSpeedCamLimitExceeded();
}

+ (NSArray<MWMRoutePoint *> *)points
{
  NSMutableArray<MWMRoutePoint *> * points = [@[] mutableCopy];
  auto const routePoints = GetFramework().GetRoutingManager().GetRoutePoints();
  for (auto const & routePoint : routePoints)
    [points addObject:[[MWMRoutePoint alloc] initWithRouteMarkData:routePoint]];
  return [points copy];
}

+ (NSInteger)pointsCount
{
  return GetFramework().GetRoutingManager().GetRoutePointsCount();
}
+ (MWMRoutePoint *)startPoint
{
  auto const routePoints = GetFramework().GetRoutingManager().GetRoutePoints();
  if (routePoints.empty())
    return nil;
  auto const & routePoint = routePoints.front();
  if (routePoint.m_pointType == RouteMarkType::Start)
    return [[MWMRoutePoint alloc] initWithRouteMarkData:routePoint];
  return nil;
}

+ (MWMRoutePoint *)finishPoint
{
  auto const routePoints = GetFramework().GetRoutingManager().GetRoutePoints();
  if (routePoints.empty())
    return nil;
  auto const & routePoint = routePoints.back();
  if (routePoint.m_pointType == RouteMarkType::Finish)
    return [[MWMRoutePoint alloc] initWithRouteMarkData:routePoint];
  return nil;
}

+ (void)enableAutoAddLastLocation:(BOOL)enable
{
  [MWMRouter router].canAutoAddLastLocation = enable;
}

+ (BOOL)canAddIntermediatePoint
{
  return GetFramework().GetRoutingManager().CouldAddIntermediatePoint();
}

+ (BOOL)isRoutePointsLimitReached
{
  // Unlike canAddIntermediatePoint, this also works before routing becomes active.
  return GetFramework().GetRoutingManager().GetRoutePointsCount() >= RoutePointsLayout::kMaxRoutePointsCount;
}

- (instancetype)initRouter
{
  self = [super init];
  if (self)
  {
    self.routeManagerTransactionId = RoutingManager::InvalidRoutePointsTransactionId();
    [MWMLocationManager addObserver:self];
    [MWMFrameworkListener addObserver:self];
    _canAutoAddLastLocation = YES;
    _routingOptions = [[MWMRoutingOptions alloc] initWithRouterType:MWMRouter.type];
    _isRestoreProcessCompleted = NO;
  }
  return self;
}

+ (void)subscribeToEvents
{
  [MWMFrameworkListener addObserver:[MWMRouter router]];
  [MWMLocationManager addObserver:[MWMRouter router]];
}

+ (void)unsubscribeFromEvents
{
  [MWMFrameworkListener removeObserver:[MWMRouter router]];
  [MWMLocationManager removeObserver:[MWMRouter router]];
}

+ (void)setType:(MWMRouterType)type
{
  if (type == self.type)
    return;

  [self doStop:NO];
  GetFramework().GetRoutingManager().SetRouter(coreRouterType(type));
  [self markRouteChanged];
}

+ (MWMRouterType)type
{
  return routerType(GetFramework().GetRoutingManager().GetRouter());
}

+ (NSString *)stringFromRouterType:(MWMRouterType)type
{
  return ToNSString(ToString(coreRouterType(type)).c_str());
}

+ (void)disableFollowMode
{
  GetFramework().GetRoutingManager().DisableFollowMode();
}
+ (void)enableTurnNotifications:(BOOL)active
{
  GetFramework().GetRoutingManager().EnableTurnNotifications(active);
}

+ (BOOL)areTurnNotificationsEnabled
{
  return GetFramework().GetRoutingManager().AreTurnNotificationsEnabled();
}

+ (void)setTurnNotificationsLocale:(NSString *)locale
{
  GetFramework().GetRoutingManager().SetTurnNotificationsLocale(locale.UTF8String);
}

+ (NSArray<NSString *> *)turnNotifications
{
  NSMutableArray<NSString *> * turnNotifications = [@[] mutableCopy];
  std::vector<std::string> notifications;
  auto announceStreets = [NSUserDefaults.standardUserDefaults boolForKey:@"UserDefaultsNeedToEnableStreetNamesTTS"];
  GetFramework().GetRoutingManager().GenerateNotifications(notifications, announceStreets);

  for (auto const & text : notifications)
    [turnNotifications addObject:@(text.c_str())];
  return [turnNotifications copy];
}

+ (void)removePointAndRebuild:(MWMRoutePoint *)point
{
  if (!point)
    return;
  if ([self pointsCount] == 1)
  {
    [self stopRouting];
    return;
  }
  RouteMarkData pt = point.routeMarkData;
  GetFramework().GetRoutingManager().RemoveRoutePoint(pt.m_pointType, pt.m_intermediateIndex);
  [[MWMNavigationDashboardManager sharedManager] onRoutePointsUpdated];
  [self markRouteChanged];
  [self rebuildWithBestRouter:NO];
}

+ (void)replacePointAndRebuild:(MWMRoutePoint *)point withPoint:(MWMRoutePoint *)newPoint
{
  if (!point)
  {
    NSAssert(NO, @"Source point can not be nil");
    return;
  }
  if (!newPoint)
  {
    NSAssert(NO, @"Target point can not be nil");
    return;
  }
  if (point.type == MWMRoutePointTypeStart)
  {
    [self buildFromPoint:newPoint bestRouter:NO];
    return;
  }
  if (point.type == MWMRoutePointTypeFinish)
  {
    // Destination setup can add the current location when this is the only route point.
    [self buildToPoint:newPoint bestRouter:NO];
    return;
  }

  auto & routingManager = GetFramework().GetRoutingManager();
  RouteMarkData pt = point.routeMarkData;
  RouteMarkData newPt = newPoint.routeMarkData;
  routingManager.ReplaceRoutePoint(pt.m_pointType, pt.m_intermediateIndex, std::move(newPt));
  [[MWMNavigationDashboardManager sharedManager] onRoutePointsUpdated];
  [self markRouteChanged];
  [self rebuildWithBestRouter:NO];
}

+ (void)reverseRoute
{
  if (!GetFramework().GetRoutingManager().ReverseRoutePoints())
    return;
  [self markRouteChanged];
  [self rebuildWithBestRouter:NO];
}

+ (void)removePoints
{
  GetFramework().GetRoutingManager().RemoveRoutePoints();
}

+ (void)addPoint:(MWMRoutePoint *)point
{
  [self addPoint:point allowOptimization:RoutingOptions::LoadRouteOptimizationFromSettings()];
}

+ (void)addPoint:(MWMRoutePoint *)point allowOptimization:(BOOL)allowOptimization
{
  if (!point)
  {
    NSAssert(NO, @"Point can not be nil");
    return;
  }

  RouteMarkData pt = point.routeMarkData;
  GetFramework().GetRoutingManager().AddRoutePoint(std::move(pt), allowOptimization);
  [[MWMNavigationDashboardManager sharedManager] onRoutePointsUpdated];
  [self markRouteChanged];
}

+ (void)continueRouteToPointAndRebuild:(MWMRoutePoint *)point
{
  if (!point)
  {
    NSAssert(NO, @"Point can not be nil");
    return;
  }

  RouteMarkData pt = point.routeMarkData;
  if (!GetFramework().GetRoutingManager().ContinueRouteToPoint(std::move(pt)))
    return;

  [[MWMNavigationDashboardManager sharedManager] onRoutePointsUpdated];
  [self markRouteChanged];
  [self rebuildWithBestRouter:NO];
}

+ (void)addPointAndRebuild:(MWMRoutePoint *)point
{
  if (!point)
    return;
  [self addPoint:point];
  [self rebuildWithBestRouter:NO];
}

+ (void)buildFromPoint:(MWMRoutePoint *)startPoint bestRouter:(BOOL)bestRouter
{
  if (!startPoint)
    return;
  [self addPoint:startPoint];
  [self rebuildWithBestRouter:bestRouter];
}

+ (void)buildToPoint:(MWMRoutePoint *)finishPoint bestRouter:(BOOL)bestRouter
{
  if (!finishPoint)
    return;
  [self addPoint:finishPoint];
  if (![self startPoint] && [MWMLocationManager lastLocation] && [MWMRouter router].canAutoAddLastLocation)
    [self addPoint:[[MWMRoutePoint alloc] initWithLastLocationAndType:MWMRoutePointTypeStart intermediateIndex:0]];
  if ([self startPoint] && [self finishPoint])
    [self rebuildWithBestRouter:bestRouter];
}

+ (void)buildApiRouteWithType:(MWMRouterType)type
                   startPoint:(MWMRoutePoint *)startPoint
                  finishPoint:(MWMRoutePoint *)finishPoint
{
  if (!startPoint || !finishPoint)
    return;

  [MWMRouter setType:type];

  auto router = [MWMRouter router];
  router.isAPICall = YES;
  [self addPoint:startPoint];
  [self addPoint:finishPoint];
  router.isAPICall = NO;

  [self rebuildWithBestRouter:NO];
}

+ (void)rebuildWithBestRouter:(BOOL)bestRouter
{
  auto & rm = GetFramework().GetRoutingManager();
  auto const & points = rm.GetRoutePoints();
  auto const pointsCount = points.size();
  if (pointsCount < 2)
  {
    [self doStop:NO];
    [[MWMMapViewControlsManager manager] onRoutePrepare];
    return;
  }
  if (bestRouter)
    self.type = routerType(rm.GetBestRouter(points.front().m_position, points.back().m_position));

  [self router].routeBuildFailed = NO;
  [[MWMMapViewControlsManager manager] onRouteRebuild];
  rm.BuildRoute();
}

+ (void)start
{
  auto const doStart = ^{
    auto & rm = GetFramework().GetRoutingManager();
    auto const routePoints = rm.GetRoutePoints();
    if (routePoints.size() >= 2)
    {
      auto p1 = [[MWMRoutePoint alloc] initWithRouteMarkData:routePoints.front()];
      auto p2 = [[MWMRoutePoint alloc] initWithRouteMarkData:routePoints.back()];

      CLLocation * lastLocation = [MWMLocationManager lastLocation];
      if (p1.isMyPosition && lastLocation)
      {
        [[MWMRoutingManager routingManager] startRoute];
        [[MWMMapViewControlsManager manager] onRouteStart];
        [self markRouteChanged];
      }
      else
      {
        // The route is not followed here, and only following saves the points, so save them for
        // restoreRouteIfNeeded.
        [self saveRoute];

        BOOL const needToRebuild = lastLocation && !p2.isMyPosition;

        [[MWMAlertViewController activeAlertController]
            presentPoint2PointAlertWithOkBlock:^{
              [self buildFromPoint:[[MWMRoutePoint alloc] initWithLastLocationAndType:MWMRoutePointTypeStart
                                                                    intermediateIndex:0]
                        bestRouter:NO];
            }
                                 needToRebuild:needToRebuild];
      }
    }
  };

  if ([MWMSettings routingDisclaimerApproved])
  {
    doStart();
  }
  else
  {
    [[MWMAlertViewController activeAlertController] presentRoutingDisclaimerAlertWithOkBlock:^{
      doStart();
      [MWMSettings setRoutingDisclaimerApproved];
    }];
  }
}

+ (void)stop:(BOOL)removeRoutePoints
{
  // End transit previews even when quick actions stop without an active route.
  GetFramework().HideRouteTransitIfNeeded();
  GetFramework().DeactivateMapSelection();
  [self doStop:removeRoutePoints];
  [self hideNavigationMapControls];
  [MWMRouter router].canAutoAddLastLocation = YES;
}

+ (void)doStop:(BOOL)removeRoutePoints
{
  [[MWMRoutingManager routingManager] stopRoutingAndRemoveRoutePoints:removeRoutePoints];
  if (removeRoutePoints)
    [[MWMRoutingManager routingManager] deleteSavedRoutePoints];
}

- (void)updateFollowingInfo
{
  if (![MWMRouter isRoutingActive])
    return;
  auto const & rm = GetFramework().GetRoutingManager();
  routing::FollowingInfo info;
  rm.GetRouteFollowingInfo(info);
  if (!info.IsValid())
    return;
  auto navManager = [MWMNavigationDashboardManager sharedManager];
  if ([MWMRouter type] == MWMRouterTypePublicTransport)
    [navManager updateTransitInfo:rm.GetTransitRouteInfo()];
  else
    [navManager updateFollowingInfo:info routePoints:[MWMRouter points] type:[MWMRouter type]];
}

#pragma mark - MWMLocationObserver

- (void)onLocationUpdate:(CLLocation *)location
{
  if (![MWMRouter isRoutingActive])
    return;
  auto tts = [MWMTextToSpeech tts];
  NSArray<NSString *> * turnNotifications = [MWMRouter turnNotifications];
  if ([MWMRouter isOnRoute] && tts.active)
  {
    [tts playTurnNotifications:turnNotifications];
    [tts playWarningSound];
  }

  [self updateFollowingInfo];
}

#pragma mark - MWMFrameworkRouteBuilderObserver

- (void)onRouteReady:(BOOL)hasWarnings
{
  self.routingOptions = [[MWMRoutingOptions alloc] initWithRouterType:MWMRouter.type];

  auto startPoint = [MWMRouter startPoint];
  if (!startPoint || !startPoint.isMyPosition)
    dispatch_async(dispatch_get_main_queue(), ^{ [MWMRouter disableFollowMode]; });

  [[MWMMapViewControlsManager manager] onRouteReady:hasWarnings];
  [self updateFollowingInfo];
  [MWMRouter startWhenBuilt];
}

- (void)processRouteBuilderEvent:(routing::RouterResultCode)code
                       countries:(storage::CountriesSet const &)absentCountries
{
  MWMMapViewControlsManager * mapViewControlsManager = [MWMMapViewControlsManager manager];
  // The usual error or download dialog is shown below, the navigation of the other phone is not started. The end of an
  // earlier build says nothing of the one that is asked for.
  if (code != routing::RouterResultCode::NoError && code != routing::RouterResultCode::HasWarnings &&
      code != routing::RouterResultCode::Cancelled)
  {
    [MWMRouter router].startWhenBuilt = NO;
    // NeedMoreMaps over a valid route leaves it usable, as on Android.
    if (code != routing::RouterResultCode::NeedMoreMaps || ![MWMRouter isRouteValid])
      [MWMRouter router].routeBuildFailed = YES;
  }
  else if (code != routing::RouterResultCode::Cancelled)
  {
    // A build that succeeded later replaces the failed one, as BuildState does on Android.
    [MWMRouter router].routeBuildFailed = NO;
  }
  switch (code)
  {
  case routing::RouterResultCode::NoError: [self onRouteReady:NO]; break;
  case routing::RouterResultCode::HasWarnings: [self onRouteReady:YES]; break;
  case routing::RouterResultCode::NeedMoreMaps:
    self.routingOptions = [[MWMRoutingOptions alloc] initWithRouterType:MWMRouter.type];
    [self presentDownloaderAlert:code countries:absentCountries];
    // NeedMoreMaps can arrive after a valid route is already built. In that case
    // the user may decline extra maps and still navigate along the current route.
    if (![MWMRouter isRouteValid])
      [[MWMNavigationDashboardManager sharedManager] onRouteError:L(@"routing_planning_error")];
    break;
  case routing::RouterResultCode::FileTooOld:
  case routing::RouterResultCode::RouteNotFound:
    self.routingOptions = [[MWMRoutingOptions alloc] initWithRouterType:MWMRouter.type];
    [self presentDownloaderAlert:code countries:absentCountries];
    [[MWMNavigationDashboardManager sharedManager] onRouteError:L(@"routing_planning_error")];
    break;
  case routing::RouterResultCode::Cancelled: [mapViewControlsManager onRoutePrepare]; break;
  case routing::RouterResultCode::StartPointNotFound:
  case routing::RouterResultCode::EndPointNotFound:
  case routing::RouterResultCode::NoCurrentPosition:
  case routing::RouterResultCode::PointsInDifferentMWM:
  case routing::RouterResultCode::InternalError:
  case routing::RouterResultCode::IntermediatePointNotFound:
  case routing::RouterResultCode::TransitRouteNotFoundNoNetwork:
  case routing::RouterResultCode::TransitRouteNotFoundTooLongPedestrian:
  case routing::RouterResultCode::RouteNotFoundRedressRouteError:
    [[MWMAlertViewController activeAlertController] presentAlert:code];
    [[MWMNavigationDashboardManager sharedManager] onRouteError:L(@"routing_planning_error")];
    break;
  }
}

- (void)processRouteBuilderProgress:(CGFloat)progress
{
  [[MWMNavigationDashboardManager sharedManager] setRouteBuilderProgress:progress];
}

- (void)processRouteRecommendation:(MWMRouterRecommendation)recommendation
{
  switch (recommendation)
  {
  case MWMRouterRecommendationRebuildAfterPointsLoading:
    // A restored route is not a change of the user.
    [MWMRouter quietly:^{
      [MWMRouter addPointAndRebuild:[[MWMRoutePoint alloc] initWithLastLocationAndType:MWMRoutePointTypeStart
                                                                     intermediateIndex:0]];
    }];
    break;
  }
}

#pragma mark - Alerts

- (void)presentDownloaderAlert:(routing::RouterResultCode)code countries:(storage::CountriesSet const &)countries
{
  MWMAlertViewController * activeAlertController = [MWMAlertViewController activeAlertController];
  if (!countries.empty())
  {
    [activeAlertController presentDownloaderAlertWithCountries:countries
        code:code
        cancelBlock:^{
          if (code == routing::RouterResultCode::NeedMoreMaps)
            return;
          if ([MWMRouter router].routeFromPeer)
            [MWMRouter finishRouting];
          else
            [MWMRouter stopRouting];
        }
        downloadBlock:^(storage::CountriesVec const & downloadCountries, MWMVoidBlock onSuccess) {
          NSMutableArray * array = [NSMutableArray arrayWithCapacity:downloadCountries.size()];
          for (auto const & cid : downloadCountries)
            [array addObject:@(cid.c_str())];
          [[MWMStorage sharedStorage] downloadNodes:array onSuccess:onSuccess];
        }
        downloadCompleteBlock:^{ [MWMRouter rebuildWithBestRouter:NO]; }];
  }
  else if ([MWMRouter hasActiveDrivingOptions])
  {
    [activeAlertController
        presentDefaultAlertWithTitle:L(@"unable_to_calc_alert_title")
                             message:L(@"unable_to_calc_alert_subtitle")
                    rightButtonTitle:L(@"settings")
                     leftButtonTitle:L(@"cancel")
                   rightButtonAction:^{ [[MapViewController sharedController] openDrivingOptions]; }];
  }
  else
  {
    [activeAlertController presentAlert:code];
  }
}

#pragma mark - Save / Load route points

+ (void)saveRoute
{
  GetFramework().GetRoutingManager().SaveRoutePoints();
}

+ (void)saveRouteIfNeeded
{
  if ([self isOnRoute])
    [self saveRoute];
}

+ (void)restoreRouteIfNeeded
{
  if ([MapsAppDelegate theApp].isDrapeEngineCreated)
  {
    auto & rm = GetFramework().GetRoutingManager();
    if ([self isRoutingActive] || ![self hasSavedRoute])
    {
      self.router.isRestoreProcessCompleted = YES;
      return;
    }
    rm.LoadRoutePoints([self](bool success)
    {
      if (success)
        [self rebuildWithBestRouter:YES];
      self.router.isRestoreProcessCompleted = YES;
    });
  }
  else
  {
    dispatch_async(dispatch_get_main_queue(), ^{ [self restoreRouteIfNeeded]; });
  }
}

+ (BOOL)isRestoreProcessCompleted
{
  return self.router.isRestoreProcessCompleted;
}

+ (BOOL)hasSavedRoute
{
  return GetFramework().GetRoutingManager().HasSavedRoutePoints();
}

+ (void)updateRoute
{
  MWMRoutingOptions * newOptions = [[MWMRoutingOptions alloc] initWithRouterType:MWMRouter.type];
  if ((self.isRoutingActive && !self.isOnRoute) && ![newOptions isEqual:[self router].routingOptions])
    [self rebuildWithBestRouter:YES];
}

+ (BOOL)hasActiveDrivingOptions
{
  return [[MWMRoutingOptions alloc] initWithRouterType:self.type].hasOptions;
}

+ (void)avoidRoadTypeAndRebuild:(MWMRoadType)type
{
  MWMRoutingOptions * options = [[MWMRoutingOptions alloc] initWithRouterType:MWMRouter.type];
  switch (type)
  {
  case MWMRoadTypeToll: options.avoidToll = YES; break;
  case MWMRoadTypeDirty: options.avoidDirty = YES; break;
  case MWMRoadTypeFerry: options.avoidFerry = YES; break;
  case MWMRoadTypeMotorway: options.avoidMotorway = YES; break;
  }
  [options save];
  [self rebuildWithBestRouter:YES];
}

+ (void)optimizeRoutePointsAndRebuild
{
  // The core keeps the approved order while following or in Ruler mode.
  if ([self isRoutingActive] && GetFramework().GetRoutingManager().OptimizeRoutePoints())
  {
    [self markRouteChanged];
    [self rebuildWithBestRouter:NO];
  }
}

#pragma mark - The route of the other phone

+ (void)quietly:(void (^)(void))action
{
  MWMRouter * router = [self router];
  router.quietCount++;
  action();
  router.quietCount--;
}

// The user of this phone has changed the route: the other phone gets the state when the action is done.
+ (void)markRouteChanged
{
  MWMRouter * router = [self router];
  if (router.quietCount > 0)
    return;
  // What the user does supersedes a start the other phone has asked for.
  router.startWhenBuilt = NO;
  router.routeFromPeer = NO;
  if (router.shareQueued)
    return;
  router.shareQueued = YES;
  dispatch_async(dispatch_get_main_queue(), ^{ [self shareRoute]; });
}

// The user closes the route. Nothing to end without a route, and a received route that failed to build was never this
// phone's: telling the other phone would end its navigation.
+ (void)markRouteClosed
{
  if ([self isRoutingActive] && !([self router].routeFromPeer && [self router].routeBuildFailed))
    [self markRouteChanged];
}

+ (void)noteRouteBuildFailed:(BOOL)failed
{
  [self router].routeBuildFailed = failed;
}

+ (void)shareRoute
{
  MWMRouter * router = [self router];
  // The route of the other phone has been taken since: it is the newest, nothing of this phone is left to tell.
  if (!router.shareQueued)
    return;
  router.shareQueued = NO;

  auto & rm = GetFramework().GetRoutingManager();
  auto const marks = rm.GetRoutePoints();
  NSMutableArray<MWMRoutePoint *> * points = [NSMutableArray arrayWithCapacity:marks.size()];
  BOOL startPoint = NO;
  for (auto const & mark : marks)
  {
    if (mark.m_pointType == RouteMarkType::Start)
    {
      // The start at the position of the car is the position of the other phone's car.
      if (mark.m_isMyPosition)
        continue;
      startPoint = YES;
    }
    [points addObject:[[MWMRoutePoint alloc] initWithRouteMarkData:mark]];
  }
  // A lone start would be taken as the finish.
  if (startPoint && points.count < 2)
    return;

  MWMNoGpsRouteMode mode = MWMNoGpsRouteModeEnded;
  if (!marks.empty())
    mode = [self isOnRoute] ? MWMNoGpsRouteModeNavigating : MWMNoGpsRouteModePlanned;
  [MWMNoGps shareRouteWithMode:mode router:static_cast<NSInteger>(rm.GetRouter()) startPoint:startPoint points:points];
}

+ (void)applyPeerRouteWithMode:(MWMNoGpsRouteMode)mode
                        router:(NSInteger)router
                    startPoint:(BOOL)startPoint
                        points:(NSArray<MWMRoutePoint *> *)points
                    senderName:(NSString *)senderName
{
  MWMRouter * state = [self router];
  state.shareQueued = NO;
  state.startWhenBuilt = NO;
  NSUInteger const first = startPoint ? 1 : 0;
  if (mode != MWMNoGpsRouteModeEnded && points.count <= first)
    return;

  // While CarPlay owns the routing, this router hears no build events: CarPlay shows the route and starts it.
  MWMCarPlayService * carPlay = MWMCarPlayService.shared;
  BOOL const inCarPlay = carPlay.ownsRouting;
  [self quietly:^{
    if (mode == MWMNoGpsRouteModeEnded)
    {
      if ([self pointsCount] > 0 || [self isRoutingActive])
        [self stop:YES];
      if (inCarPlay)
        [carPlay endPeerRoute];
      return;
    }

    [self stop:YES];
    if (router >= 0 && router < static_cast<NSInteger>(routing::RouterType::Count))
      [self setType:routerType(static_cast<routing::RouterType>(router))];

    auto const pointOf = ^MWMRoutePoint *(NSUInteger index, MWMRoutePointType type, NSUInteger stopIndex) {
      MWMRoutePoint * point = points[index];
      m2::PointD const mercatorPoint = mercator::FromLatLon(point.latitude, point.longitude);
      return [[MWMRoutePoint alloc] initWithCGPoint:CGPointMake(mercatorPoint.x, mercatorPoint.y)
                                              title:point.title
                                           subtitle:@""
                                               type:type
                                  intermediateIndex:stopIndex];
    };
    MWMRoutePoint * start = startPoint ? pointOf(0, MWMRoutePointTypeStart, 0)
                                       : [[MWMRoutePoint alloc] initWithLastLocationAndType:MWMRoutePointTypeStart
                                                                          intermediateIndex:0];
    // Start and finish first, then the stops: the order of the stops is the other phone's, it is not optimized.
    if (start)
      [self addPoint:start allowOptimization:NO];
    [self addPoint:pointOf(points.count - 1, MWMRoutePointTypeFinish, 0) allowOptimization:NO];
    for (NSUInteger i = first; i + 1 < points.count; ++i)
      [self addPoint:pointOf(i, MWMRoutePointTypeIntermediate, 0) allowOptimization:NO];
    [self rebuildWithBestRouter:NO];
    state.startWhenBuilt = !inCarPlay && mode == MWMNoGpsRouteModeNavigating;
    state.routeFromPeer = YES;
    if (inCarPlay)
      [carPlay showPeerRouteWithNavigate:mode == MWMNoGpsRouteModeNavigating];
  }];
  if (mode != MWMNoGpsRouteModeEnded)
    [Toast showWithText:[NSString stringWithFormat:L(@"nogps_route_from"), senderName]];
}

// The route of the other phone is built and it has started the navigation. It starts here only from the position of
// the car: a start from another point asks the user, see +start.
+ (void)startWhenBuilt
{
  MWMRouter * router = [self router];
  if (!router.startWhenBuilt)
    return;
  router.startWhenBuilt = NO;
  if (![MWMSettings routingDisclaimerApproved] || ![self startPoint].isMyPosition || ![MWMLocationManager lastLocation])
    return;
  [self quietly:^{ [self start]; }];
}

+ (void)showNavigationMapControls
{
  [[MWMMapViewControlsManager manager] onRouteStart];
}

+ (void)hideNavigationMapControls
{
  [[MWMMapViewControlsManager manager] onRouteStop];
}

@end
