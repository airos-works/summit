#import "SummitBridge.h"

// The app also links against the public SDK for hosted compile checks.
// Resolve the style class only inside the matching bundled Mac WebKit.
@interface SummitUserStyleSheet : NSObject
- (instancetype)initWithSource:(NSString *)source forWKWebView:(WKWebView *)view
    forMainFrameOnly:(BOOL)main includeMatchPatternStrings:(NSArray<NSString *> *)include
    excludeMatchPatternStrings:(NSArray<NSString *> *)exclude baseURL:(NSURL *)baseURL
    level:(NSInteger)level contentWorld:(WKContentWorld *)world;
@end

@interface WKUserContentController (BundledStyleSheets)
- (void)_addUserStyleSheet:(id)style;
- (void)_removeAllUserStyleSheetsAssociatedWithContentWorld:(WKContentWorld *)world;
@end

@implementation WKUserContentController (SummitStyles)
- (void)summitReplaceStyle:(NSString *)style pattern:(NSString *)pattern
{
    auto world = [WKContentWorld worldWithName:@"works.airos.summit.styles"];
    [self _removeAllUserStyleSheetsAssociatedWithContentWorld:world];
    if (!style.length || !pattern.length) return;
    auto sheet = [(SummitUserStyleSheet *)[NSClassFromString(@"_WKUserStyleSheet") alloc]
        initWithSource:style forWKWebView:nil forMainFrameOnly:NO includeMatchPatternStrings:@[pattern]
        excludeMatchPatternStrings:nil baseURL:nil level:0 /* user */ contentWorld:world];
    if (sheet) [self _addUserStyleSheet:sheet];
}
@end
