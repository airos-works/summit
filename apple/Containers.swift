import SwiftUI
import WebKit

extension Browser {
    func ownsSeparateHistory(_ space: SummitSpace) -> Bool {
        core.containers.contains { $0.identifier == space.identifier && core.hasOwnHistory($0.container) }
    }

    func setOwnHistory(_ id: UInt32, enabled: Bool, merge: Bool = false) -> String {
        let error = enabled ? core.beginOwnHistory(id) : core.endOwnHistory(id, merge: merge)
        if !enabled && !core.hasOwnHistory(id) { clearContainerActivity(id) }
        for window in profile.browsers { window.objectWillChange.send() }
        return error
    }

    func clearOwnHistory(_ id: UInt32) {
        guard core.hasOwnHistory(id) else { return }
        core.clearOwnHistory(id)
        clearContainerActivity(id)
    }

    var inheritedContainer: UInt32 {
        guard !active.hidden, validContainer(active.container) else { return 0 }
        return active.container
    }

    func validContainer(_ id: UInt32) -> Bool {
        id == 0 || core.containers.contains { $0.container == id }
    }

    func containerName(_ id: UInt32) -> String {
        if id == 0 { return "No Container" }
        if profile.temporary.contains(id) { return "Temporary · " + SummitCore.temporaryName(id) }
        return core.containers.first { $0.container == id }?.name ?? "Detached Container"
    }

    private func temporaryContainer() -> UInt32? {
        // Profile::FromJSON bounds temporaryContainers. Never write more
        // IDs than it can restore as nonpersistent stores.
        guard profile.temporary.count < 1000 else {
            notice = "Close some temporary tabs before creating another container."
            return nil
        }
        return profile.freshContainer(temporary: true)
    }

    func defaultContainer(in space: SummitSpace) -> UInt32? {
        if space.container != 0 { return space.container }
        let choice = core.newTabContainer
        if choice == -1 { return temporaryContainer() }
        return UInt32(exactly: choice) ?? 0
    }

    func newContainerTab(_ choice: UInt32?, link: URL? = nil) {
        guard showsSpaces, !active.hidden else { return }
        if let choice, !validContainer(choice) { notice = "That container is no longer available."; return }
        guard let id = choice ?? temporaryContainer() else { return }
        if let link {
            let tab = newTab(container: id, background: true, after: active)
            tab.loadInContainer(link)
            save()
        } else { newBlankTab(container: id) }
    }

    func canReopenInContainer(_ item: Tab) -> Bool {
        guard showsSpaces, !item.hidden, item.browser === self, tabs.contains(item) else { return false }
        if item.address.isEmpty { return !item.loading && item.pendingLoad == nil }
        guard let page = item.page, let url = URL(string: page.address) else { return false }
        return url.isWeb && url.user == nil && url.password == nil && !SummitCore.isSyncAuthorization(page.address)
    }

    // Keep the slot in the strip, including its group and split. A new Tab
    // gives WebKit a new configuration, history, opener and document.
    @discardableResult
    func reopen(_ item: Tab, inContainer choice: UInt32?) -> Tab? {
        guard canReopenInContainer(item), let index = tabs.firstIndex(of: item) else { return nil }
        if let choice, choice == item.container || !validContainer(choice) { return nil }
        let address = item.page.flatMap { URL(string: $0.address) }
        if !item.pinID.isEmpty, let choice {
            guard let pin = core.pins.first(where: { $0.page.pinID == item.pinID && $0.available }),
                  item.temporary || item.container == pin.page.container,
                  core.changePinContainer(item.pinID, from: pin.page.container, to: choice) else {
                notice = "The pin’s container changed or its name is ambiguous."
                return nil
            }
        }
        guard let id = choice ?? temporaryContainer() else { return nil }
        let tab = Tab(self)
        tab.number = item.number
        tab.space = item.space
        tab.container = id
        tab.pinID = item.pinID
        tab.tabName = item.tabName
        tab.tabIcon = item.tabIcon
        tab.desktop = item.desktop
        let selected = item === active
        panel = nil
        recentClose = nil
        if let view = item.existingView { paused.removeAll { $0.view === view } }
        if #available(macOS 15.4, iOS 18.4, *) { extensions.controller.didCloseTab(item) }
        #if os(macOS)
        cards.forget(item)
        #endif
        item.dispose()
        tabs[index] = tab
        if #available(macOS 15.4, iOS 18.4, *) { extensions.controller.didOpenTab(tab) }
        if selected { select(tab) }
        if let address { tab.loadInContainer(address) }
        else if selected { focusAddress = true }
        if !tab.pinID.isEmpty { pinChanged(true) }
        else { save() }
        return tab
    }
}

struct ContainerActions: View {
    @ObservedObject var browser: Browser
    var tab: Tab? = nil

    @ViewBuilder var body: some View {
        if let tab {
            if browser.canReopenInContainer(tab) {
                Menu("Reopen in Container", systemImage: "shippingbox") {
                    items(excluding: tab.container) { browser.reopen(tab, inContainer: $0) }
                }
            }
        } else if browser.showsSpaces && !browser.active.hidden {
            Menu("New Tab in Container", systemImage: "shippingbox") {
                items(excluding: nil) { browser.newContainerTab($0) }
            }
        }
    }

    @ViewBuilder private func items(excluding current: UInt32?, action: @escaping (UInt32?) -> Void) -> some View {
        if current != 0 { Button("No Container", systemImage: "globe") { action(0) } }
        Button("New Temporary Container", systemImage: "timer") { action(nil) }
        ForEach(browser.core.containers.filter { $0.container != current }, id: \.identifier) { space in
            Button(space.name, systemImage: "shippingbox") { action(space.container) }
        }
    }
}

struct ContainerSettings: View {
    @ObservedObject var browser: Browser
    var body: some View {
        if !browser.active.hidden && browser.showsSpaces {
            Section {
                Picker("New tabs open in", selection: Binding(get: { browser.core.newTabContainer }, set: {
                    browser.core.newTabContainer = $0
                    browser.spacesChanged()
                })) {
                    Text("No Container").tag(Int64(0))
                    Text("New Temporary Container").tag(Int64(-1))
                    ForEach(browser.core.containers, id: \.identifier) { space in
                        Text(space.name).tag(Int64(space.container))
                    }
                }
            } header: {
                Text("Containers")
            } footer: {
                Text("A space’s own choice takes priority. Temporary tabs share history and bookmarks with regular tabs. Their website data stays in memory until their last tab and its two-minute reopen period end, or until you quit.")
            }
            if !browser.core.containers.isEmpty {
                Section {
                    ForEach(browser.core.containers, id: \.identifier) { owner in
                        HistorySetting(browser: browser, owner: owner)
                    }
                } header: {
                    Text("Separate History")
                } footer: {
                    Text("Start an empty history for all tabs and spaces using this container. Visits, form suggestions and open tabs stay on this device. Bookmarks, saved passwords and addresses remain shared.")
                }
            }
        }
    }
}

private struct HistorySetting: View {
    @ObservedObject var browser: Browser
    let owner: SummitSpace
    @State private var ending = false
    @State private var error = ""

    var body: some View {
        Toggle(owner.name, isOn: Binding(get: { browser.core.hasOwnHistory(owner.container) }, set: { enabled in
            if enabled { error = browser.setOwnHistory(owner.container, enabled: true) }
            else { ending = true }
        }))
        .confirmationDialog("Stop keeping separate history for “\(owner.name)”?", isPresented: $ending, titleVisibility: .visible) {
            Button("Merge into Shared History") {
                error = browser.setOwnHistory(owner.container, enabled: false, merge: true)
            }
            Button("Delete Separate History", role: .destructive) {
                error = browser.setOwnHistory(owner.container, enabled: false)
            }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text("This includes remembered form values. Shared history, form values and open tabs can sync to your other devices.")
        }
        .alert("Couldn’t Change History", isPresented: Binding(get: { !error.isEmpty }, set: { if !$0 { error = "" } })) {
            Button("OK") { error = "" }
        } message: { Text(error) }
    }
}
