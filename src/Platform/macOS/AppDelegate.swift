import AppKit
import Core

final class AppDelegate: NSObject, NSApplicationDelegate, NSWindowDelegate, NSMenuItemValidation {
    let arguments: [String]
    var window: NSWindow!
    let picture = GameImageView()
    let status = NSTextView(frame: NSRect(x: 0, y: 0, width: 992, height: 120))
    private let saveWarning = NSTextField(wrappingLabelWithString: "")
    let debugPanel = NSStackView()
    var resourceWarning = ""
    private var shownSaveError = ""
    private var lastFrame: (image: CGImage, bytes: CFData?)?
    var game: GameFiles?
    var session: ScriptSession?
    var stepCount = 0
    let run = NSButton()
    var frameTimer: Timer?
    var lastFrameTime = ProcessInfo.processInfo.systemUptime
    let resume = NSButton()
    let transformed = NSButton(checkboxWithTitle: "Usar WebP locales con hashes distintos", target: nil, action: nil)
    // ponytail: the local install ships transformed WebP graphics, so the app enables them unless the user turned them off.
    static let transformedKey = "allowTransformedWebP"
    // Window settings from the game's configuration screen, kept across launches like Mware's user settings.
    /// The last game folder that loaded, so a build outside the game folder does not ask again on every launch.
    static let gameFolderKey = "gameFolder"
    static let fullScreenKey = "displayFullScreen", fixedAspectKey = "displayFixedAspect", widthKey = "displayWidth", heightKey = "displayHeight"
    var display = ScriptSession.DisplayConfig()
    var displayRevision: UInt32 = 0
    var pendingWindowSize = false
    var fittedSize: (Int32, Int32)?
    init(arguments: [String]) { self.arguments = arguments }
    func applicationDidFinishLaunching(_ notification: Notification) {
        UserDefaults.standard.register(defaults: [Self.transformedKey: true, Self.fixedAspectKey: true])
        buildMenu()
        window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 1024, height: 576), styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered, defer: false)
        window.title = "YOU and ME and HER"
        window.appearance = NSAppearance(named: .darkAqua)
        window.backgroundColor = .black; window.titlebarAppearsTransparent = true
        window.collectionBehavior.insert(.fullScreenPrimary)
        window.delegate = self; window.contentMinSize = NSSize(width: 640, height: 360)
        let content = NSView(); window.contentView = content
        picture.onKey = { [weak self] code, down in self?.session?.key(code, down: down) }
        picture.onMove = { [weak self] x, y in self?.session?.mouseMove(x: x, y: y) }
        picture.onWheel = { [weak self] notches in self?.session?.wheel(notches) }
        picture.imageScaling = .scaleProportionallyUpOrDown
        picture.setAccessibilityLabel("Pantalla del juego")
        picture.wantsLayer = true; picture.layer?.backgroundColor = NSColor.black.cgColor
        picture.setContentCompressionResistancePriority(.defaultLow, for: .vertical)
        picture.setContentHuggingPriority(.defaultLow, for: .vertical)
        status.isEditable = false; status.isSelectable = true; status.drawsBackground = false
        status.isHorizontallyResizable = false; status.isVerticallyResizable = true
        status.autoresizingMask = [.width]; status.textContainer?.widthTracksTextView = true
        status.setAccessibilityLabel("Estado del runtime y errores de compatibilidad")
        status.string = "Selecciona tu carpeta de Totono para comprobar los recursos."
        let statusScroll = NSScrollView(); statusScroll.hasVerticalScroller = true; statusScroll.drawsBackground = false; statusScroll.documentView = status
        status.textColor = .labelColor; status.font = .systemFont(ofSize: 13)
        let choose = NSButton(title: "Seleccionar carpeta", target: self, action: #selector(selectGame))
        let probe = NSButton(title: "Probar script inicial", target: self, action: #selector(probeBoot))
        resume.title = "Reanudar script"; resume.target = self; resume.action = #selector(resumeBoot); resume.isEnabled = false
        run.title = "Ejecutar"; run.target = self; run.action = #selector(toggleRun)
        let row = NSStackView(views: [choose, probe, resume, run]); row.spacing = 12
        transformed.target = self; transformed.action = #selector(reloadGraphics)
        transformed.state = UserDefaults.standard.bool(forKey: Self.transformedKey) ? .on : .off
        saveWarning.font = .systemFont(ofSize: 13)
        saveWarning.isHidden = true
        debugPanel.setViews([saveWarning, statusScroll, transformed, row], in: .leading)
        saveWarning.widthAnchor.constraint(lessThanOrEqualTo: debugPanel.widthAnchor, constant: -32).isActive = true
        debugPanel.orientation = .vertical; debugPanel.alignment = .leading; debugPanel.spacing = 10
        debugPanel.edgeInsets = NSEdgeInsets(top: 12, left: 16, bottom: 12, right: 16)
        debugPanel.isHidden = !arguments.contains("--debug")
        // ponytail: hidden arranged views are detached, so the game fills the window while the panel is off.
        let stack = NSStackView(views: [picture, debugPanel]); stack.orientation = .vertical; stack.spacing = 0
        // ponytail: .fill stretches the game view to the window height; the default gravity layout pins it to the top at its intrinsic size.
        stack.distribution = .fill; debugPanel.setHuggingPriority(.defaultHigh, for: .vertical)
        content.addSubview(stack); stack.translatesAutoresizingMaskIntoConstraints = false
        NSLayoutConstraint.activate([stack.leadingAnchor.constraint(equalTo: content.leadingAnchor), stack.trailingAnchor.constraint(equalTo: content.trailingAnchor), stack.topAnchor.constraint(equalTo: content.topAnchor), stack.bottomAnchor.constraint(equalTo: content.bottomAnchor), picture.widthAnchor.constraint(equalTo: stack.widthAnchor), picture.heightAnchor.constraint(greaterThanOrEqualToConstant: 220), debugPanel.widthAnchor.constraint(equalTo: stack.widthAnchor), statusScroll.widthAnchor.constraint(equalTo: debugPanel.widthAnchor, constant: -32), statusScroll.heightAnchor.constraint(equalToConstant: 120)])
        window.center(); window.makeKeyAndOrderFront(nil); NSApp.activate(ignoringOtherApps: true)
        window.acceptsMouseMovedEvents = true
        window.makeFirstResponder(picture)
        if let i = arguments.firstIndex(of: "--game"), i + 1 < arguments.count { load(URL(fileURLWithPath: arguments[i + 1])) }
        else {
            func isGame(_ url: URL) -> Bool {
                FileManager.default.fileExists(atPath: url.appendingPathComponent("script.npk").path)
                    && FileManager.default.fileExists(atPath: url.appendingPathComponent("cg-001.npk").path)
            }
            let root = Bundle.main.bundleURL.deletingLastPathComponent().deletingLastPathComponent()
            let saved = UserDefaults.standard.string(forKey: Self.gameFolderKey).map { URL(fileURLWithPath: $0, isDirectory: true) }
            if isGame(root) { load(root) }
            else if let saved, isGame(saved) { load(saved) }
            else { selectGame() }
        }
    }
    func buildMenu() {
        let menu = NSMenu()
        @discardableResult
        func submenu(_ title: String, _ items: [NSMenuItem]) -> NSMenu {
            let submenu = NSMenu(title: title)
            let item = NSMenuItem(); item.submenu = submenu
            items.forEach { submenu.addItem($0) }
            menu.addItem(item)
            return submenu
        }
        func item(_ title: String, _ action: Selector, _ key: String, _ modifiers: NSEvent.ModifierFlags = .command, target: AnyObject? = nil) -> NSMenuItem {
            let item = NSMenuItem(title: title, action: action, keyEquivalent: key)
            item.keyEquivalentModifierMask = modifiers; item.target = target ?? self
            return item
        }
        submenu("Totono", [
            item("Acerca de YOU and ME and HER", #selector(showAbout), ""),
            .separator(),
            item("Ocultar", #selector(NSApplication.hide(_:)), "h", target: NSApp),
            item("Ocultar otras", #selector(NSApplication.hideOtherApplications(_:)), "h", [.command, .option], target: NSApp),
            item("Mostrar todo", #selector(NSApplication.unhideAllApplications(_:)), "", target: NSApp),
            .separator(),
            item("Salir", #selector(NSApplication.terminate(_:)), "q", target: NSApp)
        ])
        submenu("Juego", [
            item("Abrir carpeta del juego…", #selector(selectGame), "o"),
            item("Reiniciar", #selector(restart), "r"),
            item("Pausar", #selector(toggleRun), "p"),
            .separator(),
            item("Usar WebP locales con hashes distintos", #selector(toggleTransformed), "")
        ])
        let fullScreen = item("Pantalla completa", #selector(NSWindow.toggleFullScreen(_:)), "f", [.command, .control])
        fullScreen.target = nil // ponytail: the key window handles it through the responder chain.
        submenu("Ver", [item("Panel de diagnóstico", #selector(toggleDebug), "d"), fullScreen])
        let windowItems = [
            item("Minimizar", #selector(NSWindow.performMiniaturize(_:)), "m"),
            item("Zoom", #selector(NSWindow.performZoom(_:)), ""),
            item("Cerrar", #selector(NSWindow.performClose(_:)), "w")
        ]
        windowItems.forEach { $0.target = nil }
        let windowsMenu = submenu("Ventana", windowItems)
        NSApp.mainMenu = menu
        NSApp.windowsMenu = windowsMenu
    }
    @objc func showAbout() {
        let files = Bundle.main.urls(forResourcesWithExtension: "txt", subdirectory: "Licenses") ?? []
        let licenses = files.sorted { $0.lastPathComponent < $1.lastPathComponent }.compactMap { url -> String? in
            guard let text = try? String(contentsOf: url, encoding: .utf8) else { return nil }
            return url.deletingPathExtension().lastPathComponent + "\n" + text
        }
        var options: [NSApplication.AboutPanelOptionKey: Any] = [.applicationName: "YOU and ME and HER"]
        if !licenses.isEmpty {
            options[.credits] = NSAttributedString(string: licenses.joined(separator: "\n\n"))
        }
        NSApp.orderFrontStandardAboutPanel(options: options)
    }
    func validateMenuItem(_ item: NSMenuItem) -> Bool {
        switch item.action {
        case #selector(toggleRun): item.title = frameTimer == nil ? "Reanudar" : "Pausar"; return game != nil
        case #selector(restart): return game != nil
        case #selector(toggleTransformed): item.state = transformed.state
        case #selector(toggleDebug): item.state = debugPanel.isHidden ? .off : .on
        default: break
        }
        return true
    }
    @objc func toggleDebug() { showDebug(debugPanel.isHidden) }
    func showDebug(_ visible: Bool = true) {
        debugPanel.isHidden = !visible
        if !visible { window.makeFirstResponder(picture) }
    }
    @objc func toggleTransformed() {
        transformed.state = transformed.state == .on ? .off : .on
        reloadGraphics()
    }
    @objc func restart() {
        stopRunning(); session = nil; resume.isEnabled = false
        startRunning()
    }
    @objc func selectGame() {
        let panel = NSOpenPanel(); panel.canChooseDirectories = true; panel.canChooseFiles = false; panel.allowsMultipleSelection = false
        panel.message = "Selecciona la carpeta que contiene script.npk y cg-001.npk."
        panel.beginSheetModal(for: window) { [weak self] response in
            if response == .OK, let url = panel.url { self?.load(url) }
        }
    }
    func load(_ url: URL) {
        stopRunning()
        session = nil; stepCount = 0; resume.isEnabled = false
        resourceWarning = ""
        updateSaveError("")
        lastFrame = nil
        do {
            let files = try GameFiles(root: url, allowTransformedWebP: transformed.state == .on); try files.validate(); game = files
            UserDefaults.standard.set(url.path, forKey: Self.gameFolderKey)
            try NutScript(files.read("media/script/main.nut")).probe()
            // ponytail: two known preview candidates; a resource browser is unnecessary for the boot probe.
            let background = files.files.keys.sorted().first(where: { $0.hasPrefix("media/cg/bg/") && $0.hasSuffix(".png") })
            var failed: [String] = [], loaded = false
            for path in [background, "media/cg/sys/config/config_bg.png"].compactMap({ $0 }) {
                do {
                    guard let image = NSImage(data: try files.read(path)) else { throw PortError("Formato de imagen no reconocido") }
                    picture.image = image; loaded = true
                    picture.setAccessibilityLabel("Vista previa de " + path)
                    status.string = "Vista previa de \(path).\nScript inicial cargado. Inicio del juego en curso."
                    break
                } catch {
                    failed.append(path)
                    if arguments.contains("--debug") { FileHandle.standardError.write(Data("\(error)\n".utf8)) }
                }
            }
            if !loaded { picture.image = nil; status.string = "No se pudo verificar una imagen de previsualización." }
            if !files.transformedResources.isEmpty { resourceWarning = "WebP local decodificado. Su hash no coincide con el original.\n"; status.string += "\n" + resourceWarning }
            if !failed.isEmpty { resourceWarning = "Recurso rechazado: \(failed[0]). Usa verify para revisar su integridad.\n"; status.string += "\n" + resourceWarning }
            fitWindow(to: try files.screenSize())
            prepareMovies(files)
            startRunning()
        } catch { game = nil; picture.image = nil; status.string = String(describing: error); showDebug() }
    }
    func fitWindow(to size: (Int32, Int32)) {
        guard !window.styleMask.contains(.fullScreen), size.0 > 0, size.1 > 0, let screen = window.screen ?? NSScreen.main else { return }
        let available = window.contentRect(forFrameRect: screen.visibleFrame).size
        let scale = min(1, available.width / CGFloat(size.0), available.height / CGFloat(size.1))
        window.setContentSize(NSSize(width: CGFloat(size.0) * scale, height: CGFloat(size.1) * scale + (debugPanel.isHidden ? 0 : debugPanel.fittingSize.height)))
        window.center(); fittedSize = size
    }
    /// The script placed the pointer (the final choice does); only a focused window may move the real one.
    func moveCursor(toGame point: (x: Double, y: Double)) {
        guard window.isKeyWindow, let inView = picture.viewPoint(forGame: point), let main = NSScreen.screens.first else { return }
        let onScreen = window.convertPoint(toScreen: picture.convert(inView, to: nil))
        CGWarpMouseCursorPosition(CGPoint(x: onScreen.x, y: main.frame.maxY - onScreen.y))
    }
    /// Movies are converted once. The small boot logos finish before the first frame; the long ones
    /// (opening, endings) convert in the background and simply have no picture if a scene reaches them first.
    func prepareMovies(_ files: GameFiles) {
        let pending = MovieCache.movies(in: files).filter { !MovieCache.isReady($0) }
        guard !pending.isEmpty else { return }
        guard MovieCache.converter != nil else {
            resourceWarning += "Los videos se omiten: instala ffmpeg (brew install ffmpeg) para convertirlos.\n"
            return
        }
        let small = pending.filter { (files.files[$0]?.1.size ?? .max) < 4 * 1024 * 1024 }
        for resource in small { try? MovieCache.prepare(resource, files: files) }
        let large = pending.filter { !small.contains($0) }
        let root = files.root, transformed = files.allowTransformedWebP
        DispatchQueue.global(qos: .utility).async {
            // A separate reader: the archive handles on the main thread are not shared across threads.
            guard let copy = try? GameFiles(root: root, allowTransformedWebP: transformed) else { return }
            for resource in large { try? MovieCache.prepare(resource, files: copy) }
        }
    }
    func storeDisplay() {
        let defaults = UserDefaults.standard
        defaults.set(display.fullScreen, forKey: Self.fullScreenKey); defaults.set(display.fixedAspect, forKey: Self.fixedAspectKey)
        defaults.set(Int(display.width), forKey: Self.widthKey); defaults.set(Int(display.height), forKey: Self.heightKey)
    }
    func applyDisplay() {
        let isFull = window.styleMask.contains(.fullScreen)
        // ponytail: like Windows, the aspect choice only matters when the game fills the whole display.
        picture.stretch = display.fullScreen && !display.fixedAspect
        if display.fullScreen != isFull { pendingWindowSize = true; window.toggleFullScreen(nil); return }
        if isFull { pendingWindowSize = true; return }
        guard let size = display.width > 0 && display.height > 0 ? (display.width, display.height) : try? game?.screenSize() else { return }
        // Only a new size moves the window; the other settings leave it where the player put it.
        if pendingWindowSize || fittedSize == nil || fittedSize! != size { fitWindow(to: size) }
        pendingWindowSize = false
    }
    func windowDidEnterFullScreen(_ notification: Notification) { syncFullScreen(true) }
    func windowDidExitFullScreen(_ notification: Notification) { syncFullScreen(false) }
    func windowDidResignKey(_ notification: Notification) { picture.releaseKeys() }
    /// Full screen can also change from the Ver menu or the green button; the configuration screen reads it back.
    func syncFullScreen(_ full: Bool) {
        if display.fullScreen != full { display.fullScreen = full; storeDisplay(); session?.setDisplayConfig(display) }
        picture.stretch = full && !display.fixedAspect
        if !full && pendingWindowSize { applyDisplay() }
    }
    @objc func reloadGraphics() {
        UserDefaults.standard.set(transformed.state == .on, forKey: Self.transformedKey)
        if let root = game?.root { load(root) }
    }
    @objc func probeBoot() {
        guard let game else { return }
        stopRunning()
        session = nil; stepCount = 0; resume.isEnabled = false
        updateSaveError("")
        do {
            let session = try ScriptSession(script: NutScript(game.read("media/script/main.nut")), files: game)
            self.session = session
            let defaults = UserDefaults.standard
            display = .init(fullScreen: defaults.bool(forKey: Self.fullScreenKey), fixedAspect: defaults.bool(forKey: Self.fixedAspectKey), width: Int32(clamping: defaults.integer(forKey: Self.widthKey)), height: Int32(clamping: defaults.integer(forKey: Self.heightKey)))
            session.setDisplayConfig(display); displayRevision = session.displayConfig.revision
            applyDisplay()
            resumeBoot()
        }
        catch { status.string = resourceWarning + String(describing: error); showDebug(); if arguments.contains("--debug") { FileHandle.standardError.write(Data("\(error)\n".utf8)) } }
    }
    @objc func resumeBoot() {
        guard let session else { return }
        defer {
            if !session.windowTitle.isEmpty { window.title = session.windowTitle }
            do {
                let size = try game?.screenSize() ?? (1024, 576)
                present(try session.render(width: size.0, height: size.1))
            } catch {
                stopRunning(); resume.isEnabled = false
                status.string += "\nRender: \(error)"; showDebug()
            }
        }
        do {
            let now = ProcessInfo.processInfo.systemUptime
            let elapsed = frameTimer == nil ? 1.0 / 60.0 : min(60, now - lastFrameTime)
            lastFrameTime = now
            stepCount += 1
            let state = try session.step(elapsed: elapsed)
            let applied = session.displayConfig
            if applied.revision != displayRevision {
                displayRevision = applied.revision; display = applied.config
                storeDisplay(); applyDisplay()
            }
            if let url = session.takeOpenURL() { NSWorkspace.shared.open(url) }
            if let warp = session.takeCursorWarp() { moveCursor(toGame: warp) }
            // The game closes itself from the title's exit button and at scripted points of the story.
            if state == .finished && session.exitRequested { NSApp.terminate(nil); return }
            // ... or restarts itself: a fresh session on the same saves.
            if state == .finished && session.rebootRequested { DispatchQueue.main.async { [weak self] in self?.restart() }; return }
            if state == .finished { stopRunning() }
            resume.isEnabled = state == .suspended
            status.string = resourceWarning + "Paso \(stepCount), \(session.spriteCount) sprites.\n" + (state == .suspended ? (frameTimer == nil ? "Script suspendido. Reanuda un paso o pulsa Ejecutar." : "Ejecutando scripts. Clic o Enter para avanzar cuando el juego lo permita.") : "Script terminado.")
            updateSaveError(session.saveError)
        } catch {
            stopRunning()
            resume.isEnabled = false
            status.string = resourceWarning + String(describing: error)
            showDebug()
            if let support = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first {
                try? Data("\(error)\n".utf8).write(to: support.appendingPathComponent("Totono/step-error.txt"))
            }
            if arguments.contains("--debug") { FileHandle.standardError.write(Data("\(error)\n".utf8)) }
        }
    }
    private func updateSaveError(_ error: String) {
        guard error != shownSaveError else { return }
        shownSaveError = error
        saveWarning.isHidden = error.isEmpty
        if !error.isEmpty {
            saveWarning.stringValue = "No se guardó la partida: \(error)"
            showDebug()
        }
    }
    private func present(_ frame: CGImage) {
        guard frame !== lastFrame?.image else { return }
        let bytes = frame.dataProvider?.data
        if let lastFrame, frame.width == lastFrame.image.width, frame.height == lastFrame.image.height,
           frame.bytesPerRow == lastFrame.image.bytesPerRow, frame.bitmapInfo == lastFrame.image.bitmapInfo,
           frame.bitsPerComponent == lastFrame.image.bitsPerComponent, frame.bitsPerPixel == lastFrame.image.bitsPerPixel,
           frame.colorSpace == lastFrame.image.colorSpace,
           let bytes, let previousBytes = lastFrame.bytes, CFDataGetLength(bytes) == CFDataGetLength(previousBytes),
           let current = CFDataGetBytePtr(bytes), let previous = CFDataGetBytePtr(previousBytes),
           memcmp(current, previous, CFDataGetLength(bytes)) == 0 { return }
        lastFrame = (frame, bytes)
        picture.image = NSImage(cgImage: frame, size: NSSize(width: frame.width, height: frame.height))
        picture.setAccessibilityLabel("Pantalla del juego")
    }
    func stopRunning() {
        frameTimer?.invalidate(); frameTimer = nil; run.title = "Ejecutar"
        window.subtitle = session == nil ? "" : "En pausa"
    }
    @objc func toggleRun() { if frameTimer != nil { stopRunning() } else { startRunning() } }
    func startRunning() {
        if session == nil || !resume.isEnabled { probeBoot() }
        guard resume.isEnabled else { return }
        lastFrameTime = ProcessInfo.processInfo.systemUptime
        let timer = Timer(timeInterval: 1.0 / 60.0, repeats: true) { [weak self] _ in self?.resumeBoot() }
        frameTimer = timer; run.title = "Pausar"; window.subtitle = ""
        RunLoop.main.add(timer, forMode: .common)
        window.makeFirstResponder(picture)
    }
    func windowShouldClose(_ sender: NSWindow) -> Bool {
        do {
            if try session?.requestClose() == true {
                status.string = "El script recibió la solicitud de cierre. Reanuda la ejecución para procesarla."
                if frameTimer == nil { showDebug() }
                return false
            }
        } catch { status.string = String(describing: error); showDebug(); return false }
        return true
    }
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}

final class GameImageView: NSImageView {
    var onKey: ((Int32, Bool) -> Void)?
    var onMove: ((Double, Double) -> Void)?
    var onWheel: ((Int32) -> Void)?
    private var wheelTravel: CGFloat = 0
    private var pressedKeys: [UInt16: Int32] = [:]
    override var acceptsFirstResponder: Bool { true }
    override var isFlipped: Bool { true }
    var stretch = false { didSet { imageScaling = stretch ? .scaleAxesIndependently : .scaleProportionallyUpOrDown } }
    private func gamePoint(_ event: NSEvent) -> (Double, Double)? {
        guard let img = image, img.size.width > 0, img.size.height > 0, bounds.width > 0, bounds.height > 0 else { return nil }
        let p = convert(event.locationInWindow, from: nil)
        let iw = img.size.width, ih = img.size.height
        if stretch { return (Double(p.x * iw / bounds.width), Double(p.y * ih / bounds.height)) }
        let s = min(bounds.width / iw, bounds.height / ih)
        guard s > 0 else { return nil }
        let ox = (bounds.width - iw * s) / 2, oy = (bounds.height - ih * s) / 2
        return (Double((p.x - ox) / s), Double((p.y - oy) / s))
    }
    func viewPoint(forGame point: (x: Double, y: Double)) -> NSPoint? {
        guard let img = image, img.size.width > 0, img.size.height > 0, bounds.width > 0, bounds.height > 0 else { return nil }
        let iw = img.size.width, ih = img.size.height
        if stretch { return NSPoint(x: CGFloat(point.x) * bounds.width / iw, y: CGFloat(point.y) * bounds.height / ih) }
        let s = min(bounds.width / iw, bounds.height / ih)
        return NSPoint(x: (bounds.width - iw * s) / 2 + CGFloat(point.x) * s, y: (bounds.height - ih * s) / 2 + CGFloat(point.y) * s)
    }
    private func reportMove(_ event: NSEvent) { if let pt = gamePoint(event) { onMove?(pt.0, pt.1) } }
    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        trackingAreas.forEach(removeTrackingArea)
        addTrackingArea(NSTrackingArea(rect: bounds, options: [.activeInKeyWindow, .mouseMoved, .inVisibleRect], owner: self, userInfo: nil))
    }
    override func mouseMoved(with event: NSEvent) { reportMove(event) }
    override func mouseDragged(with event: NSEvent) { reportMove(event) }
    override func rightMouseDragged(with event: NSEvent) { reportMove(event) }
    override func mouseDown(with event: NSEvent) { window?.makeFirstResponder(self); reportMove(event); onKey?(251, true) }
    override func rightMouseDown(with event: NSEvent) { window?.makeFirstResponder(self); reportMove(event); onKey?(252, true) }
    override func rightMouseUp(with event: NSEvent) { reportMove(event); onKey?(252, false) }
    override func mouseUp(with event: NSEvent) { reportMove(event); onKey?(251, false) }
    override func scrollWheel(with event: NSEvent) {
        // A wheel click is one notch. A trackpad sends a stream of small moves (and momentum): 40 points make a notch.
        if !event.hasPreciseScrollingDeltas { if event.scrollingDeltaY != 0 { onWheel?(event.scrollingDeltaY > 0 ? 1 : -1) }; return }
        if event.phase == .began { wheelTravel = 0 }
        wheelTravel += event.scrollingDeltaY
        let notches = (wheelTravel / 40).rounded(.towardZero)
        if notches != 0 { wheelTravel -= notches * 40; onWheel?(Int32(notches)) }
    }
    private func gameKey(_ event: NSEvent) -> Int32? {
        guard !event.modifierFlags.contains(.command), !event.isARepeat else { return nil }
        // ponytail: game expects DirectInput scan codes (ESC=1, RETURN=28, SPACE=57...), not ASCII.
        let special: [UInt16: Int32] = [36: 28, 48: 15, 49: 57, 51: 14, 53: 1, 123: 203, 124: 205, 125: 208, 126: 200, 122: 59, 120: 60, 99: 61, 118: 62, 96: 63, 97: 64, 98: 65, 100: 66, 101: 67, 109: 68, 103: 87, 111: 88]
        if let code = special[event.keyCode] { return code }
        guard let characters = event.charactersIgnoringModifiers?.uppercased(), characters.utf8.count == 1,
              let byte = characters.utf8.first else { return nil }
        let direct: [UInt8: Int32] = [48: 11, 49: 2, 50: 3, 51: 4, 52: 5, 53: 6, 54: 7, 55: 8, 56: 9, 57: 10, 65: 30, 66: 48, 67: 46, 68: 32, 69: 18, 70: 33, 71: 34, 72: 35, 73: 23, 74: 36, 75: 37, 76: 38, 77: 50, 78: 49, 79: 24, 80: 25, 81: 16, 82: 19, 83: 31, 84: 20, 85: 22, 86: 47, 87: 17, 88: 45, 89: 21, 90: 44, 45: 12, 61: 13, 91: 26, 93: 27, 59: 39, 39: 40, 96: 41, 92: 43, 44: 51, 46: 52, 47: 53]
        return direct[byte]
    }
    override func keyDown(with event: NSEvent) {
        guard let code = gameKey(event) else { return }
        pressedKeys[event.keyCode] = code
        onKey?(code, true)
    }
    override func keyUp(with event: NSEvent) {
        guard !event.modifierFlags.contains(.command), !event.isARepeat,
              let code = pressedKeys.removeValue(forKey: event.keyCode) else { return }
        onKey?(code, false)
    }
    func releaseKeys() {
        for code in pressedKeys.values { onKey?(code, false) }
        pressedKeys.removeAll()
        for code: Int32 in [42, 29, 56] { onKey?(code, false) }
    }
    override func flagsChanged(with event: NSEvent) {
        // A key pressed before Command can come up while the shortcut is active.
        if event.modifierFlags.contains(.command) { releaseKeys(); return }
        onKey?(42, event.modifierFlags.contains(.shift)); onKey?(29, event.modifierFlags.contains(.control)); onKey?(56, event.modifierFlags.contains(.option))
    }
}
