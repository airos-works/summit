import SwiftUI

struct FilterSubscriptions: View {
    @ObservedObject var browser: Browser
    @State private var entries: [SummitSubscription] = []
    @State private var address = ""
    @State private var rules = ""
    @State private var query = ""
    @State private var message = ""
    @State private var removing: SummitSubscription?
    @State private var saving = false

    private func refresh() {
        entries = SummitFilters.subscriptions()
    }

    var body: some View {
        Form {
            Section("Subscribe by address") {
                TextField("https://example.org/filters.txt", text: $address)
                    .autocorrectionDisabled()
                    #if os(iOS)
                    .keyboardType(.URL).textInputAutocapitalization(.never)
                    #endif
                Button("Subscribe") {
                    message = SummitFilters.subscribe(address)
                    if message.isEmpty { address = ""; refresh() }
                }.disabled(address.isEmpty)
                Text("Only add lists from publishers you trust. Summit downloads them when list updates are enabled.")
                    .font(.caption).foregroundStyle(.secondary)
            }
            Section("Personal rules") {
                TextEditor(text: $rules).font(.body.monospaced()).frame(minHeight: 110)
                    .autocorrectionDisabled().disabled(saving)
                    #if os(iOS)
                    .textInputAutocapitalization(.never)
                    #endif
                Button("Save Rules") {
                    saving = true
                    Task {
                        let result = await Task.detached { [rules] in SummitFilters.saveRules(rules) }.value
                        message = result.isEmpty ? "Saved. Reload open pages after the lists finish compiling." : result
                        saving = false
                    }
                }.disabled(saving)
                Text("Enter one filter per line. Some filter types require Summit’s patched engine.")
                    .font(.caption).foregroundStyle(.secondary)
            }
            Section("Optional lists") {
                TextField("Find a list", text: $query)
                ForEach(entries.filter { query.isEmpty || $0.title.localizedCaseInsensitiveContains(query)
                    || $0.group.localizedCaseInsensitiveContains(query) }, id: \.identifier) { item in
                    VStack(alignment: .leading, spacing: 4) {
                        Toggle(item.title, isOn: Binding(get: { item.enabled }, set: {
                            SummitFilters.enable(item, active: $0)
                            refresh()
                        }))
                        Text(item.group).font(.caption).bold()
                        if !item.detail.isEmpty { Text(item.detail).font(.caption).foregroundStyle(.secondary) }
                        if item.custom {
                            Button("Unsubscribe…", role: .destructive) { removing = item }
                        }
                    }
                }
            }
        }
        .formStyle(.grouped)
        .navigationTitle("Filter Lists")
        .disabled(!browser.updatesFilters)
        .task {
            browser.prepareSubscriptions()
            rules = SummitFilters.personalRules()
            while !Task.isCancelled && browser.updatesFilters {
                refresh()
                try? await Task.sleep(for: .seconds(4))
            }
        }
        .alert("Filter Lists", isPresented: Binding(get: { !message.isEmpty }, set: { if !$0 { message = "" } })) {
            Button("OK") {}
        } message: { Text(message) }
        .confirmationDialog("Remove this subscription?", isPresented: Binding(
            get: { removing != nil }, set: { if !$0 { removing = nil } }), presenting: removing) { item in
            Button("Unsubscribe", role: .destructive) {
                SummitFilters.unsubscribe(item)
                refresh()
            }
        }
    }
}
