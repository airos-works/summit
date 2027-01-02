#import "SummitBridge.h"
#include "core/EnergySaver.h"
#include <libproc.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <signal.h>
#include <map>
#include <set>

// Only ask the bundled engine for processes belonging to this app. An
// extension's web view need not have a Summit tab.
@protocol SummitProcessInfo <NSObject>
@property(nonatomic, readonly) pid_t pid;
@property(nonatomic, readonly) NSArray<WKWebView *> *webViews;
@end

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
@interface WKProcessPool (SummitTasks)
+ (NSArray<id<SummitProcessInfo>> *)_webContentProcessInfo;
+ (NSArray<id<SummitProcessInfo>> *)_networkingProcessInfo;
+ (id<SummitProcessInfo>)_gpuProcessInfo;
@end

namespace {
using namespace summit::energy;
using Starts = std::map<pid_t, uint64_t>;

int64_t Micros(uint64_t ticks)
{
    static const auto scale = [] {
        mach_timebase_info_data_t base;
        mach_timebase_info(&base);
        return static_cast<double>(base.numer) / base.denom / 1000;
    }();
    return static_cast<int64_t>(ticks * scale);
}

NSString *String(const std::string& value)
{
    return [NSString stringWithUTF8String:value.c_str()] ?: @"";
}

bool Read(pid_t pid, rusage_info_v2& usage)
{
    return pid > 0 && !proc_pid_rusage(pid, RUSAGE_INFO_V2, reinterpret_cast<rusage_info_t *>(&usage))
        && usage.ri_proc_start_abstime;
}

bool BelongsToWebKit(SummitTaskRow *row)
{
    if ([row.role isEqual:@"gpu"]) return WKProcessPool._gpuProcessInfo.pid == row.pid;
    if (![row.role isEqual:@"network"] && ![row.role isEqual:@"web"]) return false;
    NSArray<id<SummitProcessInfo>> *list = [row.role isEqual:@"network"] ?
        WKProcessPool._networkingProcessInfo : WKProcessPool._webContentProcessInfo;
    for (id<SummitProcessInfo> info in list)
        if (info.pid == row.pid) return true;
    return false;
}
}

@implementation SummitTaskRow
- (instancetype)initWithRow:(const TaskRow&)row started:(uint64_t)started measured:(BOOL)measured
{
    if (!(self = [super init])) return nil;
    _pid = row.pid;
    _started = started;
    _title = String(row.title);
    _role = String(row.role);
    _cpu = measured ? String(CpuText(row.cpu)) : @"–";
    _memory = String(MemoryText(row.memoryBytes));
    NSMutableArray *tabs = [NSMutableArray array];
    for (const auto& name : row.tabs) [tabs addObject:String(name)];
    _tabs = [tabs copy];
    return self;
}
@end

@implementation SummitTasks {
    std::vector<TaskTab> _tabs;
    std::vector<TaskProcess> _last;
    Starts _starts;
    int64_t _at;
    NSMutableSet<WKWebView *> *_views;
}

- (void)addTab:(NSString *)identifier view:(WKWebView *)view title:(NSString *)title
       private:(BOOL)hidden unloaded:(BOOL)unloaded
{
    if (view) {
        if (!_views) _views = [NSMutableSet set];
        [_views addObject:view];
    }
    _tabs.push_back({identifier.UTF8String, hidden ? "" : title.UTF8String, "", [view _webProcessIdentifier], false, bool(unloaded), bool(hidden)});
}

- (NSArray<SummitTaskRow *> *)sample
{
    std::vector<TaskPage> pages;
    std::vector<TaskProcess> now;
    Starts starts;
    auto add = [&](pid_t pid, const char *role) {
        if (pid <= 0 || starts.contains(pid)) return;
        rusage_info_v2 usage {};
        Read(pid, usage);
        starts[pid] = usage.ri_proc_start_abstime;
        now.push_back({pid, role, Micros(usage.ri_user_time + usage.ri_system_time), static_cast<int64_t>(usage.ri_resident_size)});
    };
    add(NSProcessInfo.processInfo.processIdentifier, "browser");
    for (id<SummitProcessInfo> info in WKProcessPool._webContentProcessInfo) {
        add(info.pid, "web");
        for (WKWebView *view in info.webViews) {
            if ([_views containsObject:view] || !view.configuration.websiteDataStore.isPersistent) continue;
            NSURL *url = view.URL;
            if ([url.scheme isEqual:@"webkit-extension"] || [url.scheme isEqual:@"safari-web-extension"])
                pages.push_back({info.pid, "webkit-extension:"});
            else if (url.host.length && ([url.scheme isEqual:@"https"] || [url.scheme isEqual:@"http"]))
                pages.push_back({info.pid, "https://" + std::string(url.host.UTF8String)});
        }
    }
    _views = nil;
    // A view can already have an identifier before task info is available.
    for (const auto& tab : _tabs) if (!tab.unloaded) add(tab.pid, "web");
    for (id<SummitProcessInfo> info in WKProcessPool._networkingProcessInfo) add(info.pid, "network");
    add(WKProcessPool._gpuProcessInfo.pid, "gpu");
    const auto at = Micros(mach_absolute_time());
    std::set<int> measured;
    std::erase_if(_last, [&](const TaskProcess& previous) {
        const auto pid = previous.pid;
        if (!starts.contains(pid) || !starts.at(pid) || starts.at(pid) != _starts.at(pid)) return true;
        measured.insert(pid);
        return false;
    });
    NSMutableArray *result = [NSMutableArray array];
    for (const auto& row : TaskRows(_last, now, at - _at, _tabs, pages)) {
        [result addObject:[[SummitTaskRow alloc] initWithRow:row started:row.pid ? starts.at(row.pid) : 0
                                                    measured:measured.contains(row.pid)]];
    }
    _at = at;
    _last = std::move(now);
    _starts = std::move(starts);
    _tabs.clear();
    return result;
}

- (BOOL)endProcess:(SummitTaskRow *)row
{
    if (row.pid <= 0 || row.pid == NSProcessInfo.processInfo.processIdentifier || !row.started || !BelongsToWebKit(row)) return NO;
    // Bind the request to this incarnation of the process. Never signal a
    // numeric PID that may have been recycled while confirmation was open.
    mach_port_t task = MACH_PORT_NULL;
    if (task_name_for_pid(mach_task_self(), row.pid, &task) != KERN_SUCCESS) return NO;
    audit_token_t token {};
    mach_msg_type_number_t count = TASK_AUDIT_TOKEN_COUNT;
    auto status = task_info(task, TASK_AUDIT_TOKEN, reinterpret_cast<task_info_t>(&token), &count);
    mach_port_deallocate(mach_task_self(), task);
    rusage_info_v2 usage {};
    return status == KERN_SUCCESS && count == TASK_AUDIT_TOKEN_COUNT
        && Read(row.pid, usage) && usage.ri_proc_start_abstime == row.started
        && proc_signal_with_audittoken(&token, SIGKILL) == 0;
}
@end
#pragma clang diagnostic pop

@implementation SummitPowerWarning
- (instancetype)initWithWarning:(const BusyMonitor::Warning&)warning
{
    if (!(self = [super init])) return nil;
    _site = String(warning.site);
    _cpu = String(CpuText(warning.cores));
    NSMutableArray *indices = [NSMutableArray array];
    for (auto index : warning.tabs) [indices addObject:@(index)];
    _indices = [indices copy];
    return self;
}
@end

@implementation SummitPowerMonitor {
    BusyMonitor _monitor;
    std::vector<BusyMonitor::TabInfo> _tabs;
}

- (void)addProcess:(int32_t)pid address:(NSString *)address hidden:(BOOL)hidden since:(int64_t)since exempt:(BOOL)exempt
{
    _tabs.push_back({_tabs.size(), pid, exempt ? "" : address.UTF8String, bool(hidden), since, bool(exempt)});
}

+ (int64_t)cpuMicros:(int32_t)pid
{
    rusage_info_v2 usage {};
    return Read(pid, usage) ? Micros(usage.ri_user_time + usage.ri_system_time) : -1;
}

- (NSArray<SummitPowerWarning *> *)checkAt:(int64_t)now sample:(int64_t (NS_NOESCAPE ^)(int32_t))read
{
    auto tabs = std::move(_tabs);
    _tabs.clear();
    if (!BusyMonitor::Wanted(tabs)) {
        _monitor.Record(now, {});
        return @[];
    }
    std::set<int32_t> seen;
    std::vector<BusyMonitor::Sample> samples;
    for (const auto& tab : tabs) {
        if (tab.pid <= 0 || !tab.hidden || tab.exempt || !seen.insert(tab.pid).second) continue;
        auto micros = read(tab.pid);
        if (micros >= 0) samples.push_back({tab.pid, micros});
    }
    _monitor.Record(now, samples);
    NSMutableArray *result = [NSMutableArray array];
    for (const auto& warning : _monitor.Warnings(now, tabs))
        [result addObject:[[SummitPowerWarning alloc] initWithWarning:warning]];
    return result;
}

- (void)quiet:(NSString *)site now:(int64_t)now { _monitor.Quiet(site.UTF8String, now); }
@end
