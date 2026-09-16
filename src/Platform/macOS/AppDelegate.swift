import AppKit
import Core

final class AppDelegate: NSObject, NSApplicationDelegate, NSWindowDelegate {
    let arguments: [String]
    var window: NSWindow!
    let picture = GameImageView()
    let status = NSTextView(frame: NSRect(x: 0, y: 0, width: 992, height: 120))
    var resourceWarning = ""
    var game: GameFiles?
    var session: ScriptSession?
    var stepCount = 0
    let run = NSButton()
    var frameTimer: Timer?
    var lastFrameTime = ProcessInfo.processInfo.systemUptime
    let resume = NSButton()
    let transformed = NSButton(checkboxWithTitle: "Usar WebP locales con hashes distintos", target: nil, action: nil)
    init(arguments: [String]) { self.arguments = arguments }
    func applicationDidFinishLaunching(_ notification: Notification) {
        let menu = NSMenu(), appMenu = NSMenuItem()
        menu.addItem(appMenu); appMenu.submenu = NSMenu()
        appMenu.submenu?.addItem(withTitle: "Salir de Totono", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        NSApp.mainMenu = menu
        window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 1024, height: 576), styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered, defer: false)
        window.title = "Totono Runtime · macOS ARM64 · Diagnóstico"
        window.delegate = self; window.minSize = NSSize(width: 720, height: 480)
        let content = NSView(); window.contentView = content
        picture.onKey = { [weak self] code, down in self?.session?.key(code, down: down) }
        picture.onMove = { [weak self] x, y in self?.session?.mouseMove(x: x, y: y) }
        picture.imageScaling = .scaleProportionallyUpOrDown
        picture.setAccessibilityLabel("Vista previa de un recurso local de Totono")
        picture.wantsLayer = true; picture.layer?.backgroundColor = NSColor.black.cgColor
        picture.setContentCompressionResistancePriority(.defaultLow, for: .vertical)
        picture.setContentHuggingPriority(.defaultLow, for: .vertical)
        status.isEditable = false; status.isSelectable = true; status.drawsBackground = false
        status.isHorizontallyResizable = false; status.isVerticallyResizable = true
        status.autoresizingMask = [.width]; status.textContainer?.widthTracksTextView = true
        status.setAccessibilityLabel("Estado del runtime y errores de compatibilidad")
        status.string = "Selecciona tu carpeta de Totono para comprobar los recursos."
        let statusScroll = NSScrollView(); statusScroll.hasVerticalScroller = true; statusScroll.drawsBackground = false; statusScroll.documentView = status
        status.textColor = .labelColor; status.font = .systemFont(ofSize: 16)
        let choose = NSButton(title: "Seleccionar carpeta", target: self, action: #selector(selectGame))
        let probe = NSButton(title: "Probar script inicial", target: self, action: #selector(probeBoot))
        resume.title = "Reanudar script"; resume.target = self; resume.action = #selector(resumeBoot); resume.isEnabled = false
        run.title = "Ejecutar"; run.target = self; run.action = #selector(toggleRun)
        let row = NSStackView(views: [choose, probe, resume, run]); row.spacing = 12
        transformed.target = self; transformed.action = #selector(reloadGraphics)
        let stack = NSStackView(views: [picture, statusScroll, transformed, row]); stack.orientation = .vertical; stack.alignment = .leading; stack.spacing = 12
        content.addSubview(stack); stack.translatesAutoresizingMaskIntoConstraints = false
        NSLayoutConstraint.activate([stack.leadingAnchor.constraint(equalTo: content.leadingAnchor, constant: 16), stack.trailingAnchor.constraint(equalTo: content.trailingAnchor, constant: -16), stack.topAnchor.constraint(equalTo: content.topAnchor, constant: 16), stack.bottomAnchor.constraint(equalTo: content.bottomAnchor, constant: -16), picture.widthAnchor.constraint(equalTo: stack.widthAnchor), picture.heightAnchor.constraint(greaterThanOrEqualToConstant: 220), statusScroll.widthAnchor.constraint(equalTo: stack.widthAnchor), statusScroll.heightAnchor.constraint(equalToConstant: 120)])
        window.center(); window.makeKeyAndOrderFront(nil); NSApp.activate(ignoringOtherApps: true)
        window.acceptsMouseMovedEvents = true
        if let i = arguments.firstIndex(of: "--game"), i + 1 < arguments.count { load(URL(fileURLWithPath: arguments[i + 1])) }
        else {
            let root = Bundle.main.bundleURL.deletingLastPathComponent().deletingLastPathComponent()
            if FileManager.default.fileExists(atPath: root.appendingPathComponent("script.npk").path),
               FileManager.default.fileExists(atPath: root.appendingPathComponent("cg-001.npk").path) { load(root) }
            else { selectGame() }
        }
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
        do {
            let files = try GameFiles(root: url, allowTransformedWebP: transformed.state == .on); try files.validate(); game = files
            try NutScript(files.read("media/script/main.nut")).probe()
            // ponytail: two known preview candidates; a resource browser is unnecessary for the boot probe.
            let background = files.files.keys.sorted().first(where: { $0.hasPrefix("media/cg/bg/") && $0.hasSuffix(".png") })
            var failed: [String] = [], loaded = false
            for path in [background, "media/cg/sys/config/config_bg.png"].compactMap({ $0 }) {
                do {
                    guard let image = NSImage(data: try files.read(path)) else { throw PortError("Formato de imagen no reconocido") }
                    picture.image = image; loaded = true
                    picture.setAccessibilityLabel("Vista previa de " + path)
                    status.string = "Vista previa de \(path).\nScript inicial cargado. La partida y los diálogos aún no funcionan."
                    break
                } catch {
                    failed.append(path)
                    if arguments.contains("--debug") { FileHandle.standardError.write(Data("\(error)\n".utf8)) }
                }
            }
            if !loaded { picture.image = nil; status.string = "No se pudo verificar una imagen de previsualización." }
            if !files.transformedResources.isEmpty { resourceWarning = "WebP local decodificado. Su hash no coincide con el original.\n"; status.string += "\n" + resourceWarning }
            if !failed.isEmpty { resourceWarning = "Recurso rechazado: \(failed[0]). Usa verify para revisar su integridad.\n"; status.string += "\n" + resourceWarning }

        } catch { game = nil; picture.image = nil; status.string = String(describing: error) }
    }
    @objc func reloadGraphics() { if let root = game?.root { load(root) } }
    @objc func probeBoot() {
        guard let game else { return }
        stopRunning()
        session = nil; stepCount = 0; resume.isEnabled = false
        do {
            session = try ScriptSession(script: NutScript(game.read("media/script/main.nut")), files: game)
            resumeBoot()
        }
        catch { status.string = resourceWarning + String(describing: error); if arguments.contains("--debug") { FileHandle.standardError.write(Data("\(error)\n".utf8)) } }
    }
    @objc func resumeBoot() {
        guard let session else { return }
        defer {
            if !session.windowTitle.isEmpty { window.title = session.windowTitle }
            do {
                let size = try game?.screenSize() ?? (1024, 576)
                let frame = try session.render(width: size.0, height: size.1)
                picture.image = NSImage(cgImage: frame, size: NSSize(width: Int(size.0), height: Int(size.1)))
                picture.setAccessibilityLabel("Sprites del script, ejecución de diagnóstico")
            } catch {
                stopRunning(); resume.isEnabled = false
                status.string += "\nRender: \(error)"
            }
        }
        do {
            let now = ProcessInfo.processInfo.systemUptime
            let elapsed = frameTimer == nil ? 1.0 / 60.0 : min(60, now - lastFrameTime)
            lastFrameTime = now
            stepCount += 1
            let state = try session.step(elapsed: elapsed)
            if state == .finished { stopRunning() }
            resume.isEnabled = state == .suspended
            status.string = resourceWarning + "Paso \(stepCount), \(session.spriteCount) sprites.\n" + (state == .suspended ? (frameTimer == nil ? "Script suspendido. Reanuda un paso o pulsa Ejecutar." : "Ejecutando scripts. Clic o Enter para avanzar cuando el juego lo permita.") : "Script terminado. La compatibilidad del juego sigue en desarrollo.")
        } catch {
            stopRunning()
            resume.isEnabled = false
            status.string = resourceWarning + String(describing: error)
            if arguments.contains("--debug") { FileHandle.standardError.write(Data("\(error)\n".utf8)) }
        }
    }
    func stopRunning() { frameTimer?.invalidate(); frameTimer = nil; run.title = "Ejecutar" }
    @objc func toggleRun() {
        if frameTimer != nil { stopRunning(); return }
        if session == nil || !resume.isEnabled { probeBoot() }
        guard resume.isEnabled else { return }
        lastFrameTime = ProcessInfo.processInfo.systemUptime
        let timer = Timer(timeInterval: 1.0 / 60.0, repeats: true) { [weak self] _ in self?.resumeBoot() }
        frameTimer = timer; run.title = "Pausar"
        RunLoop.main.add(timer, forMode: .common)
        window.makeFirstResponder(picture)
    }
    func windowShouldClose(_ sender: NSWindow) -> Bool {
        do {
            if try session?.requestClose() == true {
                status.string = "El script recibió la solicitud de cierre. Reanuda la ejecución para procesarla."
                return false
            }
        } catch { status.string = String(describing: error); return false }
        return true
    }
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}

final class GameImageView: NSImageView {
    var onKey: ((Int32, Bool) -> Void)?
    var onMove: ((Double, Double) -> Void)?
    override var acceptsFirstResponder: Bool { true }
    override var isFlipped: Bool { true }
    private func gamePoint(_ event: NSEvent) -> (Double, Double)? {
        guard let img = image, img.size.width > 0, img.size.height > 0, bounds.width > 0, bounds.height > 0 else { return nil }
        let p = convert(event.locationInWindow, from: nil)
        let iw = img.size.width, ih = img.size.height
        let s = min(bounds.width / iw, bounds.height / ih)
        guard s > 0 else { return nil }
        let ox = (bounds.width - iw * s) / 2, oy = (bounds.height - ih * s) / 2
        return (Double((p.x - ox) / s), Double((p.y - oy) / s))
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
    private func gameKey(_ event: NSEvent) -> Int32? {
        // ponytail: game expects DirectInput scan codes (ESC=1, RETURN=28, SPACE=57...), not ASCII.
        let special: [UInt16: Int32] = [36: 28, 48: 15, 49: 57, 51: 14, 53: 1, 123: 203, 124: 205, 125: 208, 126: 200, 122: 59, 120: 60, 99: 61, 118: 62, 96: 63, 97: 64, 98: 65, 100: 66, 101: 67, 109: 68, 103: 87, 111: 88]
        if let code = special[event.keyCode] { return code }
        guard let characters = event.charactersIgnoringModifiers?.uppercased(), characters.utf8.count == 1,
              let byte = characters.utf8.first else { return nil }
        let direct: [UInt8: Int32] = [48: 11, 49: 2, 50: 3, 51: 4, 52: 5, 53: 6, 54: 7, 55: 8, 56: 9, 57: 10, 65: 30, 66: 48, 67: 46, 68: 32, 69: 18, 70: 33, 71: 34, 72: 35, 73: 23, 74: 36, 75: 37, 76: 38, 77: 50, 78: 49, 79: 24, 80: 25, 81: 16, 82: 19, 83: 31, 84: 20, 85: 22, 86: 47, 87: 17, 88: 45, 89: 21, 90: 44, 45: 12, 61: 13, 91: 26, 93: 27, 59: 39, 39: 40, 96: 41, 92: 43, 44: 51, 46: 52, 47: 53]
        return direct[byte]
    }
    override func keyDown(with event: NSEvent) { if let code = gameKey(event) { onKey?(code, true) } }
    override func keyUp(with event: NSEvent) { if let code = gameKey(event) { onKey?(code, false) } }
    override func flagsChanged(with event: NSEvent) {
        onKey?(42, event.modifierFlags.contains(.shift)); onKey?(29, event.modifierFlags.contains(.control)); onKey?(56, event.modifierFlags.contains(.option))
    }
}
