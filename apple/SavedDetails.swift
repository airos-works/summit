import CryptoKit
import LocalAuthentication
import Security
import SwiftUI
import UniformTypeIdentifiers
import WebKit

// No profile secrets are kept in UserDefaults. The two switches only
// control whether Summit's own scripts are installed in new regular tabs.
enum DeviceVault {
    static let passwords = "SummitPasswordOffers"
    static let forms = "SummitFormOffers"

    private static func deviceKey(create: Bool) -> SymmetricKey? {
        let item: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecUseDataProtectionKeychain as String: true,
            kSecAttrService as String: "works.airos.summit.local-storage",
            kSecAttrAccount as String: "sign-ins-v1",
            kSecAttrSynchronizable as String: false
        ]
        var query = item
        query[kSecReturnData as String] = true
        var result: CFTypeRef?
        let status = SecItemCopyMatching(query as CFDictionary, &result)
        if status == errSecSuccess, let bytes = result as? Data, bytes.count == 32 {
            return SymmetricKey(data: bytes)
        }
        guard create, status == errSecItemNotFound else { return nil }
        let key = SymmetricKey(size: .bits256)
        var add = item
        add[kSecAttrAccessible as String] = kSecAttrAccessibleWhenUnlockedThisDeviceOnly
        add[kSecValueData as String] = key.withUnsafeBytes { Data($0) }
        let added = SecItemAdd(add as CFDictionary, nil)
        if added == errSecDuplicateItem { return deviceKey(create: false) }
        return added == errSecSuccess ? key : nil
    }

    static func protect(_ seal: Bool, _ input: Data, using key: SymmetricKey) -> Data? {
        let purpose = Data("Summit sign-ins v1".utf8)
        if seal { return try? AES.GCM.seal(input, using: key, authenticating: purpose).combined }
        return try? AES.GCM.open(AES.GCM.SealedBox(combined: input), using: key, authenticating: purpose)
    }

    static func configure(_ core: SummitCore) {
        core.prepareDetails { seal, input in
            guard let key = deviceKey(create: seal) else { return nil }
            return protect(seal, input, using: key)
        }
    }

    static func verify(_ reason: String, prepare: Bool = false) async -> Bool {
        let context = LAContext()
        guard (try? await context.evaluatePolicy(.deviceOwnerAuthentication, localizedReason: reason)) == true
        else { return false }
        return !prepare || deviceKey(create: true) != nil
    }
}

@MainActor
final class FieldChooser: NSObject, WKScriptMessageHandlerWithReply {
    private static let world = WKContentWorld.world(name: "works.airos.summit.fields")
    private weak var tab: Tab?
    private let passwords: Bool

    static func install(_ controller: WKUserContentController, tab: Tab) {
        guard !tab.hidden, tab.browser?.isolatedProfile == false else { return }
        for passwords in [true, false] where UserDefaults.standard.bool(forKey: passwords ? DeviceVault.passwords : DeviceVault.forms) {
            let chooser = FieldChooser(tab, passwords)
            controller.addScriptMessageHandler(chooser, contentWorld: world,
                name: passwords ? "summitPasswords" : "summitAutoFill")
            controller.addUserScript(WKUserScript(source: SummitCore.detailScript(passwords),
                injectionTime: .atDocumentStart, forMainFrameOnly: true, in: world))
        }
    }

    init(_ tab: Tab, _ passwords: Bool) {
        self.tab = tab
        self.passwords = passwords
    }

    func userContentController(_ userContentController: WKUserContentController, didReceive message: WKScriptMessage,
                               replyHandler: @escaping @MainActor (Any?, String?) -> Void) {
        guard let tab, let browser = tab.browser, let view = message.webView, let url = view.url,
              message.frameInfo.isMainFrame, message.world == Self.world,
              view === tab.existingView, browser.active === tab, !tab.hidden, !tab.reader,
              tab.dialog == nil, tab.fieldPrompt == nil, browser.panel == nil,
              UserDefaults.standard.bool(forKey: passwords ? DeviceVault.passwords : DeviceVault.forms),
              url.scheme == "https", view.hasOnlySecureContent, let body = message.body as? String else {
            replyHandler(nil, nil)
            return
        }
        let frame = message.frameInfo.securityOrigin
        guard frame.protocol == "https", url.host() == frame.host, url.port != 0,
              (url.port ?? 443) == (frame.port == 0 ? 443 : frame.port),
              let offer = browser.core.offer(body, address: url.absoluteString, secure: true,
                                             privateMode: tab.hidden, passwords: passwords, container: tab.container) else {
            replyHandler(nil, nil)
            return
        }
        let document = tab.document
        // The script's submit message needs no result. Never hold a
        // navigation open while showing a native save prompt.
        if offer.saving { replyHandler(nil, nil) }
        let prompt = FieldPrompt(offer: offer, tab: tab, document: document,
                                 reply: offer.saving ? nil : replyHandler)
        Task {
            let ready = await Task.detached { offer.prepare() }.value
            guard ready, prompt.current, tab.fieldPrompt == nil, tab.dialog == nil else {
                prompt.dismiss()
                return
            }
            tab.fieldPrompt = prompt
        }
    }
}

@MainActor
final class FieldPrompt: Identifiable {
    let offer: SummitFieldOffer
    private weak var tab: Tab?
    private let document: UUID
    private var reply: (@MainActor (Any?, String?) -> Void)?

    init(offer: SummitFieldOffer, tab: Tab, document: UUID, reply: (@MainActor (Any?, String?) -> Void)?) {
        self.offer = offer
        self.tab = tab
        self.document = document
        self.reply = reply
    }

    var current: Bool {
        guard let tab, let browser = tab.browser, browser.active === tab, !tab.hidden,
              browser.panel == nil, browser.core.detailsAvailable, !tab.reader,
              let web = tab.existingView, let url = web.url, url.scheme == "https", web.hasOnlySecureContent,
              UserDefaults.standard.bool(forKey: offer.password ? DeviceVault.passwords : DeviceVault.forms),
              SummitCore.permissionOrigin(url.absoluteString) == offer.origin else { return false }
        return offer.saving || tab.document == document
    }

    func dismiss(_ answer: String? = nil) {
        let send = reply
        reply = nil
        send?(answer, nil)
        if tab?.fieldPrompt === self { tab?.fieldPrompt = nil }
    }

    func choose(_ index: Int) {
        guard tab?.fieldPrompt === self else { return }
        tab?.fieldPrompt = nil
        Task {
            guard current, let browser = tab?.browser else { dismiss(); return }
            if offer.password {
                let ok = await DeviceVault.verify(offer.saving ? "Save this sign-in in Summit" : "Fill this field in Summit",
                                                   prepare: offer.saving)
                guard ok, current else { dismiss(); return }
            }
            if offer.saving && !offer.password {
                if !browser.core.saveAddress(offer) { browser.notice = "Could not save this address." }
                dismiss()
                return
            }
            let answer = await Task.detached { [offer] in offer.answer(UInt(index)) }.value
            if answer == nil { browser.notice = "Could not access the saved details." }
            dismiss(current ? answer : nil)
        }
    }
}

extension SummitAccount: Identifiable {}

private struct AccountEditor: View {
    @ObservedObject var browser: Browser
    let account: SummitAccount
    let changed: () async -> Void
    @State private var name = ""
    @State private var password = ""
    @State private var confirming = ""
    @State private var saving = false
    @State private var error = ""
    @Environment(\.dismiss) private var dismiss
    @Environment(\.scenePhase) private var phase

    private func save() async {
        saving = true
        defer { saving = false }
        let approved = await DeviceVault.verify("Update this saved Summit sign-in")
        let core = browser.core
        guard approved, core.detailsAvailable, !browser.active.hidden, phase != .background,
              !password.isEmpty, password == confirming else { return }
        let ok = await Task.detached { [name, password, account] in
            core.changeAccount(account, user: name, password: password)
        }.value
        password = ""
        confirming = ""
        guard ok else {
            error = "Could not update this sign-in. Check that the username is available."
            return
        }
        await changed()
        dismiss()
    }

    var body: some View {
        NavigationStack {
            Form {
                Section(account.origin) {
                    TextField("Username", text: $name).autocorrectionDisabled()
                        #if os(iOS)
                        .textInputAutocapitalization(.never)
                        #endif
                    SecureField("New password", text: $password)
                    SecureField("Confirm password", text: $confirming)
                    if !confirming.isEmpty && password != confirming {
                        Text("Passwords differ.").foregroundStyle(.red)
                    }
                    Text("This updates the saved copy in Summit. Change your password on the website separately.")
                        .font(.caption).foregroundStyle(.secondary)
                    if !error.isEmpty { Text(error).foregroundStyle(.red) }
                }
            }
            .formStyle(.grouped)
            .navigationTitle("Edit Saved Sign-in")
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancel") { dismiss() } }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Save") { Task { await save() } }
                        .disabled(password.isEmpty || password != confirming || !browser.core.detailsAvailable)
                }
            }
        }
        .privacySensitive()
        .disabled(saving)
        .interactiveDismissDisabled(saving)
        .onAppear { name = account.user }
        .onDisappear { password = ""; confirming = "" }
        .onChange(of: phase) { _, next in
            if next == .background { password = ""; confirming = ""; dismiss() }
        }
        #if os(macOS)
        .frame(width: 440, height: 360)
        #endif
    }
}

struct SavedDetailsPanel: View {
    @ObservedObject var browser: Browser
    @AppStorage(DeviceVault.passwords) private var passwords = false
    @AppStorage(DeviceVault.forms) private var forms = false
    @State private var accounts: [SummitAccount] = []
    @State private var removing: SummitAccount?
    @State private var editing: SummitAccount?
    @State private var importing = false
    @State private var busy = false
    @State private var result = ""
    @State private var report = ""
    @State private var error = ""
    @State private var clear = false
    @State private var verified = false
    @Environment(\.scenePhase) private var phase
    private var core: SummitCore { browser.core }

    private func refresh() async {
        guard core.detailsAvailable else { return }
        guard let list = await Task.detached(operation: { [core] in core.signInAccounts() }).value else {
            error = "Summit couldn’t unlock its saved sign-ins on this device."
            return
        }
        guard phase != .background, core.detailsAvailable, !browser.active.hidden else { return }
        report = ""
        accounts = list
        verified = true
    }

    private func importFile(_ file: URL) async {
        guard !busy else { return }
        busy = true
        defer { busy = false }
        guard await DeviceVault.verify("Import saved website passwords into Summit", prepare: true),
              core.detailsAvailable, !browser.active.hidden, phase != .background else { return }
        result = await Task.detached { [core] in
            let scoped = file.startAccessingSecurityScopedResource()
            defer { if scoped { file.stopAccessingSecurityScopedResource() } }
            return core.importPasswords(file)
        }.value
        await refresh()
    }

    private func checkHealth() async {
        guard !busy else { return }
        busy = true
        defer { busy = false }
        guard await DeviceVault.verify("Check Summit for weak and reused passwords"), core.detailsAvailable else { return }
        await refresh()
        let summary = await Task.detached { [core] in core.passwordReport() }.value
        if verified && core.detailsAvailable && !browser.active.hidden && phase != .background {
            report = summary ?? "Summit couldn’t open its saved sign-ins."
        }
    }

    private var settings: some View {
        Form {
            Section("New regular tabs") {
                Toggle("Offer saved sign-ins", isOn: Binding(get: { passwords }, set: { value in
                    if !value { passwords = false; return }
                    Task {
                        passwords = await DeviceVault.verify("Enable Summit’s saved sign-ins", prepare: true)
                        if !passwords { error = "Sign-ins require device authentication and access to Summit’s Keychain. Check the app’s signing settings." }
                    }
                }))
                if passwords {
                    Toggle("Ask to save passwords", isOn: Binding(get: { core.savePasswords }, set: { core.savePasswords = $0; browser.objectWillChange.send() }))
                    Toggle("Suggest strong passwords", isOn: Binding(get: { core.suggestPasswords }, set: { core.suggestPasswords = $0; browser.objectWillChange.send() }))
                }
                Toggle("Offer addresses and remember form fields", isOn: $forms)
                Text("Summit offers saved details on secure sites. Private tabs never save or fill. Form history is stored in the browser profile.")
                    .foregroundStyle(.secondary).font(.caption)
                Button("Clear Form History…", role: .destructive) { clear = true }
            }
            if !error.isEmpty { Text(error).foregroundStyle(.red) }
            if core.detailsAvailable {
                Section("Password Tools") {
                    Button("Import Passwords from CSV…") { importing = true }
                    Text("Select an export with URL, username and password columns. Existing accounts keep their saved password. A CSV is unencrypted. Keep it private.")
                        .font(.caption).foregroundStyle(.secondary)
                    if !result.isEmpty { Text(result) }
                    Button("Check for Weak and Reused Passwords") { Task { await checkHealth() } }
                    Text("This check runs on this device.").font(.caption).foregroundStyle(.secondary)
                    if !report.isEmpty { Text(report).privacySensitive() }
                }
            }
            Section("Saved sign-ins") {
                if !core.detailsAvailable { Text("Unlock Sync in a writable profile first.") }
                else if !verified {
                    Button("Show Accounts") {
                        Task {
                            if await DeviceVault.verify("Show your Summit accounts") { await refresh() }
                        }
                    }
                } else if accounts.isEmpty { Text("No saved sign-ins") }
                else {
                    ForEach(accounts.indices, id: \.self) { index in
                        let account = accounts[index]
                        HStack {
                            VStack(alignment: .leading) {
                                Text(account.origin)
                                Text(account.user).foregroundStyle(.secondary)
                            }.privacySensitive()
                            Spacer()
                            Menu {
                                Button("Edit…") { editing = account }
                                Button("Remove…", role: .destructive) { removing = account }
                            } label: { Image(systemName: "ellipsis.circle") }.accessibilityLabel("Account Options")
                        }
                    }
                }
            }
            if !core.neverSave().isEmpty {
                Section("Never save on these sites") {
                    ForEach(core.neverSave(), id: \.self) { site in
                        Button("Allow on " + site) { core.excludePasswords(false, origin: site); browser.objectWillChange.send() }
                    }
                }
            }
        }
        .formStyle(.grouped)
    }

    var body: some View {
        settings
        .disabled(busy)
        .fileImporter(isPresented: $importing, allowedContentTypes: [.commaSeparatedText]) { selection in
            if case .success(let file) = selection { Task { await importFile(file) } }
        }
        .sheet(item: $editing) { account in
            AccountEditor(browser: browser, account: account) { await refresh() }
        }
        .onChange(of: phase) { _, next in
            if next != .active { accounts = []; verified = false; report = "" }
        }
        .onChange(of: core.detailsAvailable) { _, available in
            if !available { accounts = []; verified = false; report = ""; editing = nil; removing = nil }
        }
        .confirmationDialog("Clear remembered form values in all containers?", isPresented: $clear) {
            Button("Clear Form History", role: .destructive) { core.clearForms() }
        }
        .confirmationDialog("Remove this sign-in?", isPresented: Binding(
            get: { removing != nil }, set: { if !$0 { removing = nil } }), presenting: removing) { account in
            Button("Remove", role: .destructive) {
                Task {
                    if await DeviceVault.verify("Remove this Summit sign-in"), core.detailsAvailable {
                        let removed = await Task.detached { [core] in core.forgetAccount(account) }.value
                        if !removed { error = "Could not remove the account." }
                        await refresh()
                    }
                }
            }
        }
    }
}

struct FieldBar: View {
    @ObservedObject var browser: Browser
    let prompt: FieldPrompt
    private var offer: SummitFieldOffer { prompt.offer }

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                Label(offer.origin, systemImage: offer.password ? "key" : "person.text.rectangle")
                    .font(.headline).lineLimit(1).truncationMode(.middle)
                Spacer()
                Button("Cancel") { prompt.dismiss() }
            }
            if offer.saving {
                Text(offer.summary).lineLimit(2)
                HStack {
                    Button(offer.updating ? "Update" : "Save") { prompt.choose(0) }.buttonStyle(.borderedProminent)
                    if offer.password {
                        Button("Never for This Site") {
                            if prompt.current { browser.core.excludePasswords(true, origin: offer.origin) }
                            prompt.dismiss()
                        }
                    }
                }
            } else {
                ScrollView(.horizontal, showsIndicators: false) {
                    HStack {
                        ForEach(offer.choices.indices, id: \.self) { index in
                            Button(offer.choices[index]) { prompt.choose(index) }.buttonStyle(.bordered)
                        }
                    }
                }
            }
        }.padding(12).background(.regularMaterial)
    }
}
