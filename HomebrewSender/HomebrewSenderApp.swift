import SwiftUI
import Sentry

@main
struct HomebrewSenderApp: App {
    @StateObject private var settings = AppSettings()

    init() {
        // Crash reports for released builds: anonymous, no personal data, no screenshots, no tracing.
        #if !DEBUG
        SentrySDK.start { options in
            options.dsn = "https://7c27b458f5d2e4ae9dfaeee06b774b64@o107347.ingest.us.sentry.io/4512606801428480"
            options.sendDefaultPii = false
            options.attachScreenshot = false
            options.attachViewHierarchy = false
            options.enableNetworkBreadcrumbs = false
            options.enableCaptureFailedRequests = false
            options.enableAutoPerformanceTracing = false
            options.enableUserInteractionTracing = false
            options.enableAutoSessionTracking = false
        }
        #endif
    }

    var body: some Scene {
        WindowGroup {
            ContentView()
                .environmentObject(settings)
                .onAppear { settings.appearance.apply() }
                .onChange(of: settings.appearance) { newValue in newValue.apply() }
        }
    }
}
