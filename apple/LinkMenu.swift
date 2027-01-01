import AppKit
import WebKit

// The Mac engine calls its UI delegate before tracking the native menu.
// Use its original frame hit test, including WebKit's link policy.
extension Tab {
    private enum Command: Equatable { case container(UInt32?), tab, window, privateWindow, small, tile, follower, bookmark, read }
    private struct Action {
        let document: UUID
        let url: URL
        let title: String
        let command: Command
    }

    @objc(_webView:getContextMenuFromProposedMenu:forElement:userInfo:completionHandler:)
    func linkMenu(_ web: WKWebView, proposed menu: NSMenu, element: SummitMenuElement,
                  userInfo: Any?, completion: @escaping (NSMenu?) -> Void) {
        defer {
            #if DEBUG
            if let inspectLinkMenu {
                // Headless tests receive the real hit test and menu but
                // must not enter AppKit's nested menu tracking loop.
                inspectLinkMenu(menu)
                completion(nil)
            } else { completion(menu) }
            #else
            completion(menu)
            #endif
        }
        guard web === existingView, let browser, browser.active === self || browser.paneTabs.contains(self),
              browser.tabs.contains(self) else { return }
        if element.hitTestResult.isSelected && hasReadableDocument {
            let item = NSMenuItem(title: browser.speech == nil ? "Read Selection Aloud" : "Stop Reading",
                                  action: #selector(speakSelection(_:)), keyEquivalent: "")
            item.target = self
            item.representedObject = document
            menu.insertItem(item, at: 0)
        }
        guard element.allowsFollowingLink, let url = element.hitTestResult.absoluteLinkURL,
              url.isWeb, url.user == nil, url.password == nil,
              !SummitCore.isSyncAuthorization(url.absoluteString) else { return }
        let label = element.hitTestResult.linkLabel?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        let linkTitle = label.isEmpty ? url.host ?? "" : String(label.prefix(512))
        if let native = menu.items.first(where: {
            $0.identifier?.rawValue == "WKMenuItemIdentifierOpenLinkInNewWindow"
        }) { menu.removeItem(native) }
        var index = 0
        func add(_ title: String, _ command: Command) {
            let item = NSMenuItem(title: title, action: #selector(openLink(_:)), keyEquivalent: "")
            item.representedObject = Action(document: document, url: url, title: linkTitle, command: command)
            item.target = self
            menu.insertItem(item, at: index)
            index += 1
        }
        add("Open Link in New Tab", .tab)
        if !hidden && browser.showsSpaces {
            add("Open Link in New Temporary Container", .container(nil))
            let choices = NSMenu(title: "Open Link in Container")
            func option(_ title: String, _ id: UInt32) {
                let item = NSMenuItem(title: title, action: #selector(openLink(_:)), keyEquivalent: "")
                item.representedObject = Action(document: document, url: url, title: linkTitle, command: .container(id))
                item.target = self
                choices.addItem(item)
            }
            if container != 0 { option("No Container", 0) }
            for owner in browser.core.containers where owner.container != container { option(owner.name, owner.container) }
            if !choices.items.isEmpty {
                let parent = NSMenuItem(title: choices.title, action: nil, keyEquivalent: "")
                parent.submenu = choices
                menu.insertItem(parent, at: index)
                index += 1
            }
        }
        if !browser.smallWindow {
            add("Open Link in Tiled Tab", .tile)
            add(browser.follower(of: self) == nil ? "Open Link in Tiled Follower Tab" : "Open Link in Follower Tile", .follower)
        }
        add(hidden ? "Open Link in New Private Window" : "Open Link in New Window", .window)
        add("Open Link in Small Window", .small)
        if !hidden { add("Open Link in New Private Window", .privateWindow) }
        add("Bookmark Link", .bookmark)
        add("Add Link to Reading List", .read)
        menu.insertItem(.separator(), at: index)
    }

    @objc private func speakSelection(_ sender: NSMenuItem) {
        guard let browser, sender.target === self, sender.representedObject as? UUID == document,
              browser.active === self || browser.paneTabs.contains(self) else { return }
        if browser.speech != nil { browser.stopReading(); return }
        if browser.active !== self { browser.select(self) }
        browser.readAloud(self, selectionOnly: true)
    }

    @objc private func openLink(_ sender: NSMenuItem) {
        let tab = self
        guard let action = sender.representedObject as? Action, sender.target === self,
              existingView != nil, document == action.document, let browser,
              browser.active === tab || browser.paneTabs.contains(tab),
              let url = URL(string: browser.core.navigation(action.url.absoluteString, from: tab.address)),
              url.isWeb, !SummitCore.isSyncAuthorization(url.absoluteString) else { return }
        if browser.active !== tab { browser.select(tab) }
        switch action.command {
        case .container(let choice):
            browser.newContainerTab(choice, link: url)
        case .tab:
            browser.linkedTab(from: tab, url: url, background: true).load(URLRequest(url: url))
        case .small:
            browser.openSmallWindow(url: url)
        case .window, .privateWindow:
            let hidden = tab.hidden || action.command == .privateWindow
            let child = browser.launchWindow(small: false, hidden: hidden)
            child.active.space = tab.space
            child.active.container = hidden ? 0 : tab.container
            child.active.open(url.absoluteString)
        case .tile, .follower:
            let follow = action.command == .follower
            if follow, let target = browser.follower(of: tab) {
                target.open(url.absoluteString)
                return
            }
            let next = browser.newTab(hidden: tab.hidden, source: tab, background: true, after: tab)
            next.open(url.absoluteString)
            guard browser.tabs.contains(next) else { return }
            if browser.layout.join(next.number, anchor: tab.number, edge: "right") ||
                browser.layout.join(next.number, anchor: tab.number, edge: "") {
                if follow { browser.layout.follow(tab.number, withPage: next.number) }
                browser.applyOrder()
                browser.select(tab)
            } else { browser.notice = "No room in this layout. The link opened in a background tab." }
        case .bookmark:
            browser.bookmark(SummitPage(address: url.absoluteString, title: action.title))
        case .read:
            browser.readLater(SummitPage(address: url.absoluteString, title: action.title))
        }
    }
}
