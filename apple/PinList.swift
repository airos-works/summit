import SwiftUI

#if os(macOS)
struct PinDraft: Identifiable {
    let id = UUID()
    let pin: SummitPin
}

struct PinForm: View {
    @ObservedObject var browser: Browser
    let draft: PinDraft
    @State private var name = ""
    @State private var address = ""
    @State private var failed = false
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            Text("Edit Pin").font(.headline)
            Form {
                TextField("Name", text: $name, prompt: Text("Use page title"))
                TextField("Address", text: $address)
            }
            if failed {
                Text("Check the web address. If the pin changed in another window, reopen the editor.")
                    .foregroundStyle(.red).font(.callout).fixedSize(horizontal: false, vertical: true)
            }
            HStack {
                Spacer()
                Button("Cancel") { dismiss() }.keyboardShortcut(.cancelAction)
                Button("Save") {
                    if browser.changePin(draft.pin, name: name, address: address) { dismiss() }
                    else { failed = true }
                }.keyboardShortcut(.defaultAction)
            }
        }
        .padding(20).frame(width: 440)
        .onAppear {
            name = draft.pin.customName
            address = draft.pin.page.address
        }
    }
}
#endif

struct PinFolderPrompt: ViewModifier {
    @ObservedObject var browser: Browser
    @State private var title = ""
    func body(content: Content) -> some View {
        content.alert("New Pin Folder", isPresented: $browser.creatingPinFolder) {
            TextField("Name", text: $title)
            Button("Cancel", role: .cancel) { title = "" }
            Button("Save") {
                if !browser.active.hidden && browser.showsSpaces {
                    browser.pinChanged(browser.core.addPinFolder(title, space: browser.active.space, favorite: false))
                }
                title = ""
            }.disabled(title.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
        }
    }
}

// A pin is shared across windows. It needs a web view only when opened.
struct PinList: View {
    @ObservedObject var browser: Browser
    @State private var naming = false
    @State private var editing: SummitPin?
    @State private var title = ""
    @State private var folded = Set<String>()
    private var core: SummitCore { browser.core }
    private var space: String { browser.active.space }

    private func visible(_ pins: [SummitPin]) -> [SummitPin] {
        var hidden = folded
        return pins.filter { pin in
            guard !hidden.contains(pin.parent) else {
                hidden.insert(pin.page.pinID)
                return false
            }
            return pin.favorite || pin.page.space == space
        }
    }

    var body: some View {
        let pins = core.pins
        if !pins.isEmpty {
            Section("Pinned Tabs") {
                ForEach(visible(pins), id: \.page.pinID) { pin in
                    row(pin, pins: pins)
                }
                Button("New Pin Folder…", systemImage: "folder.badge.plus") {
                    editing = nil
                    title = ""
                    naming = true
                }
                .alert(editing == nil ? "New Pin Folder" : "Rename", isPresented: $naming) {
                    TextField("Name", text: $title)
                    Button("Cancel", role: .cancel) {}
                    Button("Save") {
                        if let editing {
                            browser.pinChanged(core.renamePin(editing.page.pinID, title: title))
                        } else {
                            browser.pinChanged(core.addPinFolder(title, space: space, favorite: false))
                        }
                    }.disabled(title.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
                }
            }
            Text("Open Tabs").font(.headline)
        }
    }

    private func row(_ pin: SummitPin, pins: [SummitPin]) -> some View {
        let page = pin.page
        let id = page.pinID
        return HStack {
            if pin.folder {
                Button {
                    if !folded.insert(id).inserted { folded.remove(id) }
                } label: {
                    Label(page.title, systemImage: folded.contains(id) ? "folder" : "folder.fill")
                }
            } else {
                Button { browser.openPin(pin) } label: {
                    VStack(alignment: .leading) {
                        Label(page.title, systemImage: pin.favorite ? "star.fill" : "pin.fill").lineLimit(1)
                        if !pin.available { Text("Page or container unavailable").font(.caption) }
                    }
                }.disabled(!pin.available)
            }
            Spacer()
            Menu {
                if pin.available && browser.tabs.contains(where: { $0.pinID == id }) {
                    Button("Return to Pinned Address") { browser.openPin(pin, reset: true) }
                }
                #if os(macOS)
                if pin.available {
                    Button("Edit Pin…") {
                        browser.panel = nil
                        browser.editingPin = PinDraft(pin: pin)
                    }
                }
                #endif
                Button("Rename…") { editing = pin; title = page.title; naming = true }
                Menu("Move to") {
                    if !pin.favorite || !pin.parent.isEmpty {
                        Button("Favorites") { move(pin, favorite: true, space: "") }
                    }
                    ForEach(core.spaces, id: \.identifier) { target in
                        if pin.favorite || target.identifier != page.space || !pin.parent.isEmpty {
                            Button(target.name) { move(pin, favorite: false, space: target.identifier) }
                        }
                    }
                    ForEach(pins.filter { $0.folder && $0.page.pinID != id && $0.page.pinID != pin.parent },
                            id: \.page.pinID) { folder in
                        Button(folder.page.title, systemImage: "folder") {
                            move(pin, favorite: folder.favorite, space: folder.page.space, parent: folder.page.pinID)
                        }
                    }
                }
                Button(pin.folder ? "Ungroup Folder" : "Unpin") { browser.pinChanged(core.unpin(id)) }
            } label: { Image(systemName: "ellipsis.circle") }.accessibilityLabel("Pin Options")
        }.buttonStyle(.borderless).padding(.leading, CGFloat(pin.depth) * 12)
    }

    private func move(_ pin: SummitPin, favorite: Bool, space: String, parent: String = "") {
        browser.pinChanged(core.movePin(pin.page.pinID, space: space, favorite: favorite, parent: parent))
    }
}
