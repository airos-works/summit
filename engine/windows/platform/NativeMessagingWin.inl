/* Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause */

// Native messaging hosts on Windows (#946), part of
// WebExtensionContextAPINativeMessagingHaiku.cpp (in namespace WebKit): the registry names a host's
// manifest, first Summit's own keys, then those of the browser that the
// package is made for, as programs register themselves there. Each host is
// asked about before it runs for an extension the first time.

static String nativeHostRegistryValue(HKEY root, const String& key, DWORD view)
{
    wchar_t value[32768];
    DWORD size = sizeof(value);
    if (::RegGetValueW(root, key.wideCharacters().span().data(), nullptr, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | view, nullptr, value, &size) != ERROR_SUCCESS)
        return { };
    return String(value);
}

// The manifests that are registered for a name, in the order they count.
static Vector<NativeHostDirectory> nativeHostManifestsWin(WebExtensionPackageFamily family, const String& name)
{
    Vector<NativeHostDirectory> manifests;
    auto look = [&](ASCIILiteral path, NativeHostManifestFormat format) {
        auto key = makeString(path, name);
        for (HKEY root : { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE }) {
            for (DWORD view : { RRF_SUBKEY_WOW6432KEY, RRF_SUBKEY_WOW6464KEY }) {
                if (auto manifest = nativeHostRegistryValue(root, key, view); !manifest.isEmpty())
                    manifests.append({ manifest, format });
            }
        }
    };
    look("Software\\airOS\\Summit\\NativeMessagingHosts\\"_s, NativeHostManifestFormat::Either);
    if (family != WebExtensionPackageFamily::Firefox) {
        look("Software\\Google\\Chrome\\NativeMessagingHosts\\"_s, NativeHostManifestFormat::Chrome);
        look("Software\\Chromium\\NativeMessagingHosts\\"_s, NativeHostManifestFormat::Chrome);
    }
    if (family != WebExtensionPackageFamily::Chrome)
        look("Software\\Mozilla\\NativeMessagingHosts\\"_s, NativeHostManifestFormat::Firefox);
    return manifests;
}

// A full path on a drive: never one on the network, nor a device or a stream.
static bool isLocalPathWin(const String& path)
{
    return path.length() > 3 && path.length() < 32000 && isASCIIAlpha(path[0]) && path[1] == ':' && (path[2] == '\\' || path[2] == '/')
        && path.find(':', 2) == notFound && !path.contains('"') && !path.contains('\0')
        && ::GetDriveTypeW(std::array<wchar_t, 4> { static_cast<wchar_t>(path[0]), L':', L'\\', 0 }.data()) != DRIVE_REMOTE;
}

static bool isBatchFileWin(const String& program)
{
    return program.endsWithIgnoringASCIICase(".bat"_s) || program.endsWithIgnoringASCIICase(".cmd"_s);
}

// As CommandLineToArgvW reads it.
static String quotedArgumentWin(const String& argument)
{
    StringBuilder result;
    result.append('"');
    unsigned slashes = 0;
    for (auto character : StringView(argument).codeUnits()) {
        if (character == '\\') {
            ++slashes;
            continue;
        }
        for (unsigned i = 0; i < (character == '"' ? slashes * 2 + 1 : slashes); ++i)
            result.append('\\');
        slashes = 0;
        result.append(character);
    }
    for (unsigned i = 0; i < slashes * 2; ++i)
        result.append('\\');
    result.append('"');
    return result.toString();
}

// A running host. Messages and its exit are reported on the main thread.
class NativeMessagingHostHaiku : public ThreadSafeRefCounted<NativeMessagingHostHaiku> {
public:
    using MessageHandler = Function<void(String&&)>;
    using ExitHandler = Function<void(String&&)>;

    static RefPtr<NativeMessagingHostHaiku> launch(const NativeHostLaunchHaiku& launch)
    {
        auto command = quotedArgumentWin(launch.program);
        for (auto& argument : launch.arguments)
            command = makeString(command, ' ', quotedArgumentWin(argument));
        String application = launch.program;
        if (isBatchFileWin(launch.program)) {
            // The command processor reads these itself.
            if (command.contains('%') || command.contains('^') || command.contains('!') || command.containsOnly<[](char16_t c) { return c >= ' '; }>() == false)
                return nullptr;
            for (auto& argument : launch.arguments) {
                if (argument.contains('"'))
                    return nullptr;
            }
            wchar_t system[MAX_PATH];
            auto length = ::GetSystemDirectoryW(system, MAX_PATH);
            if (!length || length >= MAX_PATH)
                return nullptr;
            application = makeString(String(system), "\\cmd.exe"_s);
            command = makeString("cmd.exe /d /v:off /s /c \""_s, command, '"');
        }

        // Only these two ends go to the host, whatever else can be inherited.
        SECURITY_ATTRIBUTES inherited { sizeof(inherited), nullptr, TRUE };
        HANDLE input[2], output[2];
        if (!::CreatePipe(&input[0], &input[1], &inherited, 64 * 1024))
            return nullptr;
        if (!::CreatePipe(&output[0], &output[1], &inherited, 64 * 1024)) {
            ::CloseHandle(input[0]);
            ::CloseHandle(input[1]);
            return nullptr;
        }
        ::SetHandleInformation(input[1], HANDLE_FLAG_INHERIT, 0);
        ::SetHandleInformation(output[0], HANDLE_FLAG_INHERIT, 0);
        HANDLE nothing = ::CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherited, OPEN_EXISTING, 0, nullptr);

        HANDLE handles[] = { input[0], output[1], nothing };
        SIZE_T size = 0;
        ::InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        Vector<uint8_t> storage(size);
        auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.mutableSpan().data());
        PROCESS_INFORMATION process { };
        BOOL started = FALSE;
        if (nothing != INVALID_HANDLE_VALUE && ::InitializeProcThreadAttributeList(attributes, 1, 0, &size)) {
            if (::UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr)) {
                STARTUPINFOEXW startup { };
                startup.StartupInfo.cb = sizeof(startup);
                startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
                startup.StartupInfo.hStdInput = input[0];
                startup.StartupInfo.hStdOutput = output[1];
                startup.StartupInfo.hStdError = nothing;
                startup.lpAttributeList = attributes;
                Vector<wchar_t> line;
                line.append(command.wideCharacters().span());
                if (line.isEmpty() || line.last())
                    line.append(L'\0');
                // Suspended until it is in its job, with which what it starts ends too.
                started = ::CreateProcessW(application.wideCharacters().span().data(), line.mutableSpan().data(), nullptr, nullptr, TRUE,
                    CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                    String { FileSystem::parentPath(launch.program.impl()) }.wideCharacters().span().data(), &startup.StartupInfo, &process);
            }
            ::DeleteProcThreadAttributeList(attributes);
        }
        ::CloseHandle(input[0]);
        ::CloseHandle(output[1]);
        if (nothing != INVALID_HANDLE_VALUE)
            ::CloseHandle(nothing);
        if (!started) {
            ::CloseHandle(input[1]);
            ::CloseHandle(output[0]);
            return nullptr;
        }
        HANDLE job = ::CreateJobObjectW(nullptr, nullptr);
        if (job) {
            // A host may start a program that is to stay, as with other browsers.
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits { };
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_BREAKAWAY_OK;
            ::SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
            if (!::AssignProcessToJobObject(job, process.hProcess)) {
                ::CloseHandle(job);
                job = nullptr;
            }
        }
        ::ResumeThread(process.hThread);
        ::CloseHandle(process.hThread);
        return adoptRef(*new NativeMessagingHostHaiku(process.hProcess, job, input[1], output[0]));
    }

    ~NativeMessagingHostHaiku()
    {
        if (m_input)
            ::CloseHandle(m_input);
        if (m_job)
            ::CloseHandle(m_job);
        ::CloseHandle(m_process);
    }

    // Starts reading; call once, on the main thread.
    void start(MessageHandler&& messageHandler, ExitHandler&& exitHandler)
    {
        ASSERT(isMainThread());
        m_messageHandler = WTF::move(messageHandler);
        m_exitHandler = WTF::move(exitHandler);
        Thread::create("Native messaging host"_s, [protectedThis = Ref { *this }] {
            protectedThis->read();
        })->detach();
    }

    void send(const String& messageJSON)
    {
        ASSERT(isMainThread());
        auto message = makeUTF8CString(messageJSON);
        if (message.length() > maximumMessageToHost)
            return;
        m_writer->dispatch([protectedThis = Ref { *this }, message = WTF::move(message)] {
            Locker locker { protectedThis->m_inputLock };
            HANDLE input = protectedThis->m_input;
            uint32_t length = message.length();
            if (!input || !writeAll(input, std::as_bytes(std::span { &length, 1 })) || !writeAll(input, std::as_bytes(message.span())))
                return;
        });
    }

    // Closes its input, which asks it to finish, and ends it if it does not.
    void terminate()
    {
        ASSERT(isMainThread());
        m_messageHandler = nullptr;
        m_exitHandler = nullptr;
        m_writer->dispatch([protectedThis = Ref { *this }] {
            Locker locker { protectedThis->m_inputLock };
            if (auto input = std::exchange(protectedThis->m_input, nullptr))
                ::CloseHandle(input);
        });
        RunLoop::mainSingleton().dispatchAfter(2_s, [protectedThis = Ref { *this }] {
            if (!protectedThis->m_exited)
                protectedThis->end();
        });
    }

private:
    NativeMessagingHostHaiku(HANDLE process, HANDLE job, HANDLE input, HANDLE output)
        : m_process(process)
        , m_job(job)
        , m_input(input)
        , m_output(output)
        , m_writer(WorkQueue::create("Native messaging host writer"_s))
    {
    }

    void end()
    {
        if (!m_job || !::TerminateJobObject(m_job, 1))
            ::TerminateProcess(m_process, 1);
    }

    static bool writeAll(HANDLE file, std::span<const std::byte> data)
    {
        while (!data.empty()) {
            DWORD written = 0;
            if (!::WriteFile(file, data.data(), static_cast<DWORD>(std::min<size_t>(data.size(), 64 * 1024)), &written, nullptr) || !written)
                return false;
            data = data.subspan(written);
        }
        return true;
    }

    static bool readAll(HANDLE file, std::span<std::byte> data)
    {
        while (!data.empty()) {
            DWORD got = 0;
            if (!::ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &got, nullptr) || !got)
                return false;
            data = data.subspan(got);
        }
        return true;
    }

    void read()
    {
        String error = "Native host has exited."_s;
        while (true) {
            uint32_t length = 0;
            if (!readAll(m_output, std::as_writable_bytes(std::span { &length, 1 })))
                break;
            if (length > maximumMessageFromHost) {
                error = "The native host sent a message over the 1 MB limit."_s;
                end();
                break;
            }
            Vector<uint8_t> payload(length);
            if (!readAll(m_output, std::as_writable_bytes(payload.mutableSpan())))
                break;
            RunLoop::mainSingleton().dispatch([protectedThis = Ref { *this }, message = String::fromUTF8(payload.span()).isolatedCopy()]() mutable {
                if (protectedThis->m_messageHandler)
                    protectedThis->m_messageHandler(WTF::move(message));
            });
        }
        ::CloseHandle(m_output);
        ::WaitForSingleObject(m_process, INFINITE);
        RunLoop::mainSingleton().dispatch([protectedThis = Ref { *this }, error = error.isolatedCopy()]() mutable {
            protectedThis->m_exited = true;
            if (auto handler = std::exchange(protectedThis->m_exitHandler, nullptr))
                handler(WTF::move(error));
            protectedThis->m_messageHandler = nullptr;
        });
    }

    const HANDLE m_process;
    const HANDLE m_job;
    Lock m_inputLock;
    HANDLE m_input WTF_GUARDED_BY_LOCK(m_inputLock);
    const HANDLE m_output;
    const Ref<WorkQueue> m_writer;
    MessageHandler m_messageHandler;
    ExitHandler m_exitHandler;
    bool m_exited { false };
};

// Asks the browser, which keeps the answer for this extension and program.
static void askForNativeHostWin(WebExtensionContext& context, const String& name, const std::optional<NativeHostLaunchHaiku>& launch, CompletionHandler<void(bool)>&& completion)
{
    RefPtr controller = context.extensionController();
    if (!launch || !controller || !context.isLoaded())
        return completion(false);
    ExtensionPermissionPromptHaiku::Details details;
    details.extensionIdentifier = context.uniqueIdentifier();
    details.extensionName = context.extension().displayName();
    details.permissions = { "nativeMessagingHost"_s, name, launch->program };
    controller->nativePermissionPrompts()->request(context.privilegedIdentifier().toUInt64(), WTF::move(details),
        [completion = WTF::move(completion)](std::expected<bool, status_t> allowed) mutable {
            completion(allowed && *allowed);
        });
}
