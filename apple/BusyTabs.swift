import SwiftUI
import WebKit

struct PowerWarning: Identifiable {
    let id = UUID()
    let site: String
    let cpu: String
    let targets: [TaskManager.Target]
    let issued: Int64
}

// One monitor across windows. A process shared with a visible or exempt
// page must never be attributed to the hidden page alone.
@MainActor
final class BusyTabs {
    private var monitor = SummitPowerMonitor()
    private var timer: Task<Void, Never>?
    private var profile: BrowserProfile { BrowserProfile.shared }

    func start() {
        guard timer == nil, profile.core.busyTabWarnings else { return }
        timer = Task { [weak self] in
            while !Task.isCancelled {
                do { try await Task.sleep(for: .seconds(10), tolerance: .seconds(1)) } catch { break }
                self?.check(at: TabUse.now, sample: SummitPowerMonitor.cpuMicros)
            }
        }
    }

    func stop() {
        timer?.cancel()
        timer = nil
        monitor = SummitPowerMonitor()
    }

    func enable(_ enabled: Bool) {
        profile.core.busyTabWarnings = enabled
        if enabled { start() } else { stop() }
        for browser in profile.browsers { browser.powerWarning = nil }
    }

    private func exempt(_ tab: Tab, _ web: WKWebView) -> Bool {
        tab.hidden || tab.temporary || tab.browser?.privateWindow != false || tab.failure != nil
            || SummitCore.isSyncAuthorization(tab.address) || profile.core.keepAwake(tab.address)
            || web.summitAudible || web.summitPictureInPicture()
            || web.cameraCaptureState != .none || web.microphoneCaptureState != .none
            || web.summitDisplayCapture() != 0 || web.summitSystemAudioCapture() != 0
    }

    func current(_ warning: PowerWarning, in browser: Browser) -> [Tab] {
        guard browser.powerWarning?.id == warning.id, profile.core.busyTabWarnings else { return [] }
        return warning.targets.compactMap { target in
            guard let tab = browser.tabs.first(where: { $0.dragID == target.id }),
                  target == TaskManager.Target(tab, in: browser), tab.use.lastUsed <= warning.issued,
                  tab !== browser.active, !browser.paneTabs.contains(tab),
                  let web = tab.existingView, !exempt(tab, web) else { return nil }
            return tab
        }
    }

    func check(at now: Int64, sample: (Int32) -> Int64) {
        guard profile.core.busyTabWarnings else { return }
        var tabs: [Tab] = []
        for browser in profile.browsers {
            if let warning = browser.powerWarning, current(warning, in: browser).isEmpty {
                browser.powerWarning = nil
            }
            let visible = Set(browser.paneTabs)
            for tab in browser.tabs {
                guard let web = tab.existingView else { continue }
                let pid = web.summitProcessID()
                guard pid > 0 else { continue }
                let hidden = tab !== browser.active && !visible.contains(tab)
                let skip = exempt(tab, web)
                monitor.addProcess(pid, address: skip ? "" : tab.address, hidden: hidden,
                                   since: tab.use.lastUsed, exempt: skip)
                tabs.append(tab)
            }
        }
        for result in monitor.check(at: now, sample: sample) {
            let pages = result.indices.map { tabs[$0.intValue] }
            for browser in profile.browsers where browser.powerWarning == nil {
                let local = pages.filter { $0.browser === browser }
                guard !local.isEmpty else { continue }
                browser.powerWarning = PowerWarning(site: result.site, cpu: result.cpu,
                    targets: local.map { TaskManager.Target($0, in: browser) }, issued: TabUse.now)
            }
        }
    }

    enum Answer { case keep, always, unload }

    func answer(_ answer: Answer, warning: PowerWarning, in browser: Browser) async {
        let tabs = current(warning, in: browser)
        guard !tabs.isEmpty else { return }
        if answer == .unload {
            var kept = 0
            for tab in tabs {
                guard await tab.safeToRelease(), current(warning, in: browser).contains(tab) else {
                    kept += 1
                    continue
                }
                browser.unload(tab)
            }
            if kept > 0 { browser.notice = "Kept tabs with possible unsaved changes or ongoing activity." }
        } else if answer == .always {
            let sites = profile.core.keepAwakeSites + [warning.site]
            guard profile.core.saveKeepAwakeSites(sites.joined(separator: ", ")) else {
                browser.notice = "Couldn’t add this site to the keep-awake list."
                return
            }
        } else {
            monitor.quiet(warning.site, now: TabUse.now)
        }
        for owner in profile.browsers where owner.powerWarning?.site == warning.site {
            if answer != .unload || owner.powerWarning?.id == warning.id { owner.powerWarning = nil }
        }
    }
}

struct PowerNotice: View {
    @ObservedObject var browser: Browser
    @State private var confirm: PowerWarning?
    private var monitor: BusyTabs { browser.profile.power }

    var body: some View {
        if let warning = browser.powerWarning, !browser.active.hidden {
            let pages = monitor.current(warning, in: browser)
            if !pages.isEmpty {
                VStack(alignment: .leading, spacing: 8) {
                    Label("\(warning.site) used \(warning.cpu) of a processor core in the background for two minutes.",
                          systemImage: "bolt.fill")
                        .lineLimit(3)
                    HStack {
                        Button("Keep Running") { Task { await monitor.answer(.keep, warning: warning, in: browser) } }
                        Button("Always for This Site") { Task { await monitor.answer(.always, warning: warning, in: browser) } }
                        Button(pages.count == 1 ? "Unload Tab" : "Unload Tabs") { confirm = warning }
                    }
                }
                .padding(14).frame(maxWidth: 535)
                .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 12))
                .padding(12)
                .alert("Unload background tabs?", isPresented: Binding(get: { confirm != nil },
                    set: { if !$0 { confirm = nil } }), presenting: confirm) { request in
                    Button("Unload", role: .destructive) { Task { await monitor.answer(.unload, warning: request, in: browser) } }
                    Button("Cancel", role: .cancel) {}
                } message: { _ in
                    Text("Pages will load again when selected. Unsaved work may be lost.")
                }
            }
        }
    }
}
