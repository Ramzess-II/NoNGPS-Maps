#import "MWMShareLinkProvider.h"

NS_ASSUME_NONNULL_BEGIN

NS_SWIFT_NAME(ActivityViewController)
@interface MWMActivityViewController : UIActivityViewController

+ (instancetype)shareControllerForEditorViral;

+ (instancetype)shareControllerForMyPosition:(CLLocationCoordinate2D)location provider:(MWMShareLinkProvider)provider;

+ (instancetype)shareControllerForCurrentPlacePageWithProvider:(MWMShareLinkProvider)provider;

+ (instancetype)shareControllerForURL:(nullable NSURL *)url
                              message:(NSString *)message
                          displayName:(nullable NSString *)displayName
                    completionHandler:(nullable UIActivityViewControllerCompletionWithItemsHandler)completionHandler;

- (void)presentInParentViewController:(UIViewController *)parentVC anchorView:(nullable UIView *)anchorView;

@end

NS_ASSUME_NONNULL_END
