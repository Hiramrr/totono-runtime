import AppKit
import Core

final class AppDelegate: NSObject, NSApplicationDelegate, NSWindowDelegate {
    let arguments: [String]
    var window: NSWindow!
    let picture = NSImageView()
    let status = NSTextView(frame: NSRect(x: 0, y: 0, width: 992, height: 120))
    var resourceWarning = ""
    var game: GameFiles?
    var session: ScriptSession?
    let resume = NSButton()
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
        let row = NSStackView(views: [choose, probe, resume]); row.spacing = 12
        let stack = NSStackView(views: [picture, statusScroll, row]); stack.orientation = .vertical; stack.alignment = .leading; stack.spacing = 12
        content.addSubview(stack); stack.translatesAutoresizingMaskIntoConstraints = false
        NSLayoutConstraint.activate([stack.leadingAnchor.constraint(equalTo: content.leadingAnchor, constant: 16), stack.trailingAnchor.constraint(equalTo: content.trailingAnchor, constant: -16), stack.topAnchor.constraint(equalTo: content.topAnchor, constant: 16), stack.bottomAnchor.constraint(equalTo: content.bottomAnchor, constant: -16), picture.widthAnchor.constraint(equalTo: stack.widthAnchor), picture.heightAnchor.constraint(greaterThanOrEqualToConstant: 220), statusScroll.widthAnchor.constraint(equalTo: stack.widthAnchor), statusScroll.heightAnchor.constraint(equalToConstant: 120)])
        window.center(); window.makeKeyAndOrderFront(nil); NSApp.activate(ignoringOtherApps: true)
        if let i = arguments.firstIndex(of: "--game"), i + 1 < arguments.count { load(URL(fileURLWithPath: arguments[i + 1])) }
        else { selectGame() }
    }
    @objc func selectGame() {
        let panel = NSOpenPanel(); panel.canChooseDirectories = true; panel.canChooseFiles = false; panel.allowsMultipleSelection = false
        panel.message = "Selecciona la carpeta que contiene script.npk y cg-001.npk."
        panel.beginSheetModal(for: window) { [weak self] response in
            if response == .OK, let url = panel.url { self?.load(url) }
        }
    }
    func load(_ url: URL) {
        session = nil; resume.isEnabled = false
        resourceWarning = ""
        do {
            let files = try GameFiles(root: url); try files.validate(); game = files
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
            if !failed.isEmpty { resourceWarning = "Recurso rechazado: \(failed[0]). Usa verify para revisar su integridad.\n"; status.string += "\n" + resourceWarning }

        } catch { game = nil; picture.image = nil; status.string = String(describing: error) }
    }
    @objc func probeBoot() {
        guard let game else { return }
        session = nil; resume.isEnabled = false
        do {
            session = try ScriptSession(script: NutScript(game.read("media/script/main.nut")), files: game)
            resumeBoot()
        }
        catch { status.string = resourceWarning + String(describing: error); if arguments.contains("--debug") { FileHandle.standardError.write(Data("\(error)\n".utf8)) } }
    }
    @objc func resumeBoot() {
        guard let session else { return }
        defer { if !session.windowTitle.isEmpty { window.title = session.windowTitle } }
        do {
            let state = try session.step()
            resume.isEnabled = state == .suspended
            status.string = resourceWarning + (state == .suspended ? "Script suspendido. Puedes reanudar la misma VM. Esta prueba aún no reproduce la partida." : "Script terminado. La compatibilidad del juego sigue en desarrollo.")
        } catch {
            resume.isEnabled = false
            status.string = resourceWarning + String(describing: error)
            if arguments.contains("--debug") { FileHandle.standardError.write(Data("\(error)\n".utf8)) }
        }
    }
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}
