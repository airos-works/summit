import SwiftUI

// A draft belongs to this sheet only. The shared Panel owns provider
// selection, form validation, busy states and recovery after a failure.
struct SyncSettings: View {
    @ObservedObject var browser: Browser
    @State private var panel: SummitSyncPanel?
    @State private var fields: [SummitSyncField] = []
    @State private var values: [String: String] = [:]
    @State private var confirming = false
    @State private var verifying = false
    @State private var verificationFailed = false
    @State private var forgetting: SummitSyncDevice?

    private func reload() {
        guard let next = panel?.refresh() else { return }
        fields = next
        values = [:]
        for field in fields where !field.identifier.isEmpty {
            values[field.identifier] = field.value
        }
        confirming = false
    }

    private func press(_ action: String) {
        guard let panel else { return }
        if panel.needsVerification(action, values: values) {
            guard !verifying else { return }
            verifying = true
            let submitted = values
            Task {
                defer { verifying = false }
                let approved = await DeviceVault.verify("Allow access to Summit sign-ins for sync", prepare: true)
                guard self.panel === panel, submitted == values else { return }
                if approved { perform(action, panel) }
                else { verificationFailed = true }
            }
        } else { perform(action, panel) }
    }

    private func perform(_ action: String, _ panel: SummitSyncPanel) {
        panel.press(action, values: values)
        for field in fields where field.kind == "password" { values[field.identifier] = nil }
        browser.runSync()
        reload()
    }

    @ViewBuilder private func row(_ field: SummitSyncField) -> some View {
        let id = field.identifier
        let binding = Binding(get: { values[id] ?? "" }, set: { values[id] = $0 })
        switch field.kind {
        case "heading":
            Text(field.label).font(.headline)
        case "note":
            Text(field.label).font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
        case "problem":
            Label(field.label, systemImage: "exclamationmark.triangle").foregroundStyle(.red)
        case "choice":
            Toggle(field.label, isOn: Binding(get: { values[id] == "1" }, set: { values[id] = $0 ? "1" : "0" }))
        case "provider", "interval":
            Picker(field.label, selection: binding) {
                ForEach(field.options.indices, id: \.self) { i in
                    Text(field.labels[i]).tag(field.options[i])
                }
            }.onChange(of: binding.wrappedValue) { _, selected in
                if field.kind == "provider" && selected != field.value && field.options.contains(selected) {
                    press("provider")
                }
            }
        case "text", "password":
            VStack(alignment: .leading) {
                Text(field.label).font(.caption).foregroundStyle(.secondary)
                Group {
                    if field.kind == "password" { SecureField(field.label, text: binding) }
                    else { TextField(field.label, text: binding) }
                }
                .labelsHidden().textFieldStyle(.roundedBorder)
                .autocorrectionDisabled()
                #if os(iOS)
                .textInputAutocapitalization(.never)
                #endif
            }
        case "primary":
            Button(field.label) { press(id) }.buttonStyle(.borderedProminent)
        case "button":
            Button(field.label, role: id == "forget" ? .destructive : nil) {
                if id == "save", panel?.changesCategories(values) == true { confirming = true }
                else { press(id) }
            }
        default: EmptyView()
        }
    }

    var body: some View {
        Form {
            Section {
                ForEach(fields.indices, id: \.self) { index in row(fields[index]) }
            }
            ForEach(browser.core.syncDevices(), id: \.identifier) { device in
                Section {
                    ForEach(device.tabs.indices, id: \.self) { index in
                        let page = device.tabs[index]
                        Button {
                            browser.newTab().open(page.address)
                        } label: {
                            VStack(alignment: .leading) {
                                Text(page.title.isEmpty ? page.address : page.title).lineLimit(1)
                                Text(page.address).font(.caption).foregroundStyle(.secondary).lineLimit(1)
                            }
                        }
                    }
                    Button("Remove from List", role: .destructive) { forgetting = device }
                } header: {
                    Text(device.name + " · " + device.detail)
                }
            }
        }
        .formStyle(.grouped)
        .disabled(verifying)
        .alert("Sign-in sync requires device authentication and access to Summit’s Keychain.", isPresented: $verificationFailed) {
            Button("OK") {}
        }
        .task {
            panel = browser.core.syncPanel()
            while !Task.isCancelled {
                reload()
                try? await Task.sleep(for: .milliseconds(350))
            }
        }
        .onDisappear { values = [:]; fields = []; panel = nil }
        .confirmationDialog("Change what this device syncs?", isPresented: $confirming) {
            Button("Apply Changes") { press("save") }
        } message: {
            Text("Newly selected data will merge with the vault. Turning off a category leaves its data on the drive.")
        }
        .confirmationDialog("Remove this device from the list?", isPresented: Binding(
            get: { forgetting != nil }, set: { if !$0 { forgetting = nil } }), presenting: forgetting) { device in
            Button("Remove", role: .destructive) {
                browser.core.forgetDevice(device.identifier)
                browser.runSync()
                forgetting = nil
            }
        }
    }
}
