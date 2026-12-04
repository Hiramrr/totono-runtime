import UIKit
import AVFoundation
import Core

/// iPad host: the same ScriptSession the Mac app drives, drawn into a layer and fed by touch, trackpad and keyboard.
///
/// The game folder is the app's Documents folder (visible in Files and in Finder when the iPad is connected):
/// it must contain script.npk, cg-001.npk and the other archives, optionally patch/_base.npk, and the movies
/// converted on the Mac in Documents/Movies.
final class GameViewController: UIViewController {
    let screen = GameView()
    let message = UILabel()
    let toolbar = GameToolbar()
    private let saveBanner = UIStackView()
    private let saveMessage = UILabel()
    private var shownSaveError = ""
    private var saveBannerTimer: Timer?
    var game: GameFiles?
    var session: ScriptSession?
    var link: CADisplayLink?
    var lastTimestamp: CFTimeInterval = 0
    var paused = false
    /// A script step can spin the run loop (a message box waits for its answer); the display link must not re-enter it.
    var stepping = false
    var display = ScriptSession.DisplayConfig()
    var displayRevision: UInt32 = 0
    var canvas: (Int32, Int32) = (1024, 576)
    static let fixedAspectKey = "displayFixedAspect"

    var documents: URL { FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0] }

    override func loadView() {
        view = screen
        screen.backgroundColor = .black
        screen.onKey = { [weak self] code, down in self?.session?.key(code, down: down) }
        screen.onMove = { [weak self] x, y in self?.session?.mouseMove(x: x, y: y) }
        screen.onWheel = { [weak self] notches in self?.session?.wheel(notches) }
        screen.onTouch = { [weak self] in self?.toolbar.stopSkipping() }
        screen.onLayoutChange = { [weak self] in self?.view.setNeedsLayout() }
        toolbar.onKey = { [weak self] code, down in self?.session?.key(code, down: down) }
        toolbar.isHidden = true
        screen.addSubview(toolbar)
        message.numberOfLines = 0; message.textColor = .white; message.textAlignment = .center
        message.font = .systemFont(ofSize: 17)
        message.translatesAutoresizingMaskIntoConstraints = false
        screen.addSubview(message)
        saveMessage.numberOfLines = 0
        saveMessage.textColor = .white
        saveMessage.font = .preferredFont(forTextStyle: .subheadline)
        saveMessage.adjustsFontForContentSizeCategory = true
        saveBanner.addArrangedSubview(saveMessage)
        saveBanner.isLayoutMarginsRelativeArrangement = true
        saveBanner.layoutMargins = UIEdgeInsets(top: 8, left: 12, bottom: 8, right: 12)
        saveBanner.backgroundColor = UIColor.black.withAlphaComponent(0.85)
        saveBanner.layer.cornerRadius = 4
        saveBanner.isUserInteractionEnabled = false
        saveBanner.isHidden = true
        saveBanner.translatesAutoresizingMaskIntoConstraints = false
        screen.addSubview(saveBanner)
        let safeArea = screen.safeAreaLayoutGuide
        NSLayoutConstraint.activate([
            message.centerXAnchor.constraint(equalTo: screen.centerXAnchor),
            message.centerYAnchor.constraint(equalTo: screen.centerYAnchor),
            message.widthAnchor.constraint(lessThanOrEqualTo: screen.widthAnchor, multiplier: 0.8),
            saveBanner.centerXAnchor.constraint(equalTo: safeArea.centerXAnchor),
            saveBanner.topAnchor.constraint(equalTo: safeArea.topAnchor, constant: 12),
            saveBanner.leadingAnchor.constraint(greaterThanOrEqualTo: safeArea.leadingAnchor, constant: 16),
            saveBanner.widthAnchor.constraint(lessThanOrEqualToConstant: 480)
        ])
    }
    override func viewDidLoad() {
        super.viewDidLoad()
        UserDefaults.standard.register(defaults: [Self.fixedAspectKey: true])
        load()
    }
    /// Docks the buttons in the black band under the picture when there is room, else on the right edge.
    override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        let bounds = screen.bounds, safe = screen.safeAreaInsets
        let picture = screen.pictureRect
        let band = bounds.maxY - picture.maxY
        toolbar.docked = band >= 64
        let size = toolbar.sizeThatFits(bounds.size)
        let width = min(size.width, bounds.width - 24)
        if toolbar.docked {
            toolbar.frame = CGRect(x: (bounds.width - width) / 2, y: picture.maxY + (band - size.height) / 2,
                                   width: width, height: size.height)
        } else {
            let height = min(size.height, bounds.height - safe.top - safe.bottom - 24)
            toolbar.frame = CGRect(x: bounds.maxX - safe.right - 10 - width, y: (bounds.height - height) / 2, width: width, height: height)
        }
    }
    override var prefersStatusBarHidden: Bool { true }
    override var prefersHomeIndicatorAutoHidden: Bool { true }
    override var preferredScreenEdgesDeferringSystemGestures: UIRectEdge { .all }
    override var canBecomeFirstResponder: Bool { true }
    override func viewDidAppear(_ animated: Bool) { super.viewDidAppear(animated); becomeFirstResponder() }

    func load() {
        stop(); session = nil; game = nil; toolbar.isHidden = true
        updateSaveError("")
        let root = documents
        let manager = FileManager.default
        var exclusion = URLResourceValues()
        exclusion.isExcludedFromBackup = true
        let assets = (try? manager.contentsOfDirectory(at: root, includingPropertiesForKeys: [.isRegularFileKey, .isDirectoryKey])) ?? []
        for var asset in assets {
            let values = try? asset.resourceValues(forKeys: [.isRegularFileKey, .isDirectoryKey])
            if (values?.isRegularFile == true && asset.pathExtension.lowercased() == "npk") ||
                (values?.isDirectory == true && ["patch", "Movies"].contains(asset.lastPathComponent)) {
                try? asset.setResourceValues(exclusion)
            }
        }
        guard manager.fileExists(atPath: root.appendingPathComponent("script.npk").path),
              manager.fileExists(atPath: root.appendingPathComponent("cg-001.npk").path) else {
            show("Copia los archivos .npk del juego (script.npk, cg-001.npk, voice.npk, sound.npk, font.npk, system.npk y la carpeta patch) a la carpeta de esta app en Archivos o en el Finder del Mac, y vuelve a abrirla.\n\nToca la pantalla para volver a buscarlos.")
            screen.onTapWithoutGame = { [weak self] in self?.load() }
            return
        }
        screen.onTapWithoutGame = nil
        do {
            let files = try GameFiles(root: root, allowTransformedWebP: true)
            // dx.npk only feeds the ffmpeg conversion, which happens on the Mac; the iPad plays Documents/Movies.
            do { try files.validate() } catch where String(describing: error).contains("media/dx/") {}
            game = files
            canvas = (try? files.screenSize()) ?? (1024, 576)
            screen.canvas = CGSize(width: Int(canvas.0), height: Int(canvas.1))
            try boot()
        } catch { fail(error) }
    }
    func boot() throws {
        guard let game else { return }
        let session = try ScriptSession(script: NutScript(game.read("media/script/main.nut")), files: game)
        self.session = session
        updateSaveError("")
        display = .init(fullScreen: true, fixedAspect: UserDefaults.standard.bool(forKey: Self.fixedAspectKey), width: 0, height: 0)
        session.setDisplayConfig(display); displayRevision = session.displayConfig.revision
        screen.stretch = !display.fixedAspect
        message.isHidden = true
        toolbar.isHidden = false
        start()
    }
    func start() {
        guard link == nil, session != nil else { return }
        let link = CADisplayLink(target: self, selector: #selector(tick(_:)))
        link.preferredFrameRateRange = CAFrameRateRange(minimum: 30, maximum: 60, preferred: 60)
        link.isPaused = paused
        link.add(to: .main, forMode: .common)
        self.link = link; lastTimestamp = 0
    }
    func stop() { link?.invalidate(); link = nil; toolbar.stopSkipping() }
    func setPaused(_ value: Bool) { if value { toolbar.stopSkipping() }; paused = value; link?.isPaused = value; lastTimestamp = 0 }

    @objc func tick(_ link: CADisplayLink) {
        guard !stepping, let session else { return }
        stepping = true; defer { stepping = false }
        let elapsed = lastTimestamp == 0 ? 1.0 / 60.0 : min(60, link.timestamp - lastTimestamp)
        lastTimestamp = link.timestamp
        do {
            let state = try session.step(elapsed: elapsed)
            let applied = session.displayConfig
            if applied.revision != displayRevision {
                displayRevision = applied.revision; display = applied.config
                UserDefaults.standard.set(display.fixedAspect, forKey: Self.fixedAspectKey)
                // On the iPad the game always fills the screen; the aspect choice decides between bars and stretching.
                screen.stretch = !display.fixedAspect
            }
            if let url = session.takeOpenURL() { UIApplication.shared.open(url) }
            _ = session.takeCursorWarp() // there is no pointer to move under a finger
            if state == .finished {
                // iPadOS apps do not quit themselves: the title's exit button and reboots start the game again.
                stop(); self.session = nil
                DispatchQueue.main.async { [weak self] in do { try self?.boot() } catch { self?.fail(error) } }
                return
            }
            screen.present(try session.render(width: canvas.0, height: canvas.1))
            updateSaveError(session.saveError)
        } catch { fail(error) }
    }
    func fail(_ error: Error) {
        stop(); toolbar.isHidden = true
        updateSaveError("")
        show(String(describing: error) + "\n\nToca la pantalla para reintentar.")
        if let support = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first {
            let dir = support.appendingPathComponent("Totono", isDirectory: true)
            try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
            try? Data("\(error)\n".utf8).write(to: dir.appendingPathComponent("step-error.txt"))
        }
        screen.onTapWithoutGame = { [weak self] in self?.load() }
    }
    func show(_ text: String) {
        message.text = text; message.isHidden = false
    }
    private func updateSaveError(_ error: String) {
        guard error != shownSaveError else { return }
        shownSaveError = error
        saveBannerTimer?.invalidate()
        saveBannerTimer = nil
        saveBanner.isHidden = error.isEmpty
        guard !error.isEmpty else { return }
        let text = "No se guardó la partida: \(error)"
        saveMessage.text = text
        UIAccessibility.post(notification: .announcement, argument: text)
        saveBannerTimer = Timer.scheduledTimer(withTimeInterval: 4, repeats: false) { [weak saveBanner] _ in
            saveBanner?.isHidden = true
        }
    }

    // Hardware keyboards (Magic Keyboard, Smart Keyboard) report HID usages; the game expects DirectInput scan codes.
    static let keyMap: [Int: Int32] = {
        var map: [Int: Int32] = [40: 28, 41: 1, 42: 14, 43: 15, 44: 57, 45: 12, 46: 13, 47: 26, 48: 27, 49: 43, 51: 39, 52: 40, 53: 41, 54: 51, 55: 52, 56: 53,
                                 79: 205, 80: 203, 81: 208, 82: 200, 224: 29, 228: 29, 225: 42, 229: 42, 226: 56, 230: 56, 68: 87, 69: 88]
        let letters: [Int32] = [30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50, 49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44]
        for (i, code) in letters.enumerated() { map[4 + i] = code }          // a…z
        for i in 0..<9 { map[30 + i] = Int32(2 + i) }                         // 1…9
        map[39] = 11                                                          // 0
        for i in 0..<10 { map[58 + i] = Int32(59 + i) }                       // F1…F10
        return map
    }()
    func handle(_ presses: Set<UIPress>, down: Bool) -> Bool {
        var handled = false
        for press in presses {
            guard let key = press.key, let code = Self.keyMap[key.keyCode.rawValue] else { continue }
            session?.key(code, down: down); handled = true
        }
        return handled
    }
    override func pressesBegan(_ presses: Set<UIPress>, with event: UIPressesEvent?) { if !handle(presses, down: true) { super.pressesBegan(presses, with: event) } }
    override func pressesEnded(_ presses: Set<UIPress>, with event: UIPressesEvent?) { if !handle(presses, down: false) { super.pressesEnded(presses, with: event) } }
    override func pressesCancelled(_ presses: Set<UIPress>, with event: UIPressesEvent?) { if !handle(presses, down: false) { super.pressesCancelled(presses, with: event) } }
}

/// Draws the frame and turns touches into the mouse the game was written for.
///
/// One finger is the left button: a tap clicks, holding and dragging drags (volume sliders, scroll bars).
/// Two fingers are the right button when tapped (hides the text box / opens the menu) and the wheel when
/// slid up or down (text history). A trackpad or mouse works as on the Mac, hover included.
final class GameView: UIView {
    var onKey: ((Int32, Bool) -> Void)?
    var onMove: ((Double, Double) -> Void)?
    var onWheel: ((Int32) -> Void)?
    var onTapWithoutGame: (() -> Void)?
    /// Any finger on the game itself (lets go of a latched skip).
    var onTouch: (() -> Void)?
    var onLayoutChange: (() -> Void)?
    var canvas = CGSize(width: 1024, height: 576) { didSet { if canvas != oldValue { onLayoutChange?() } } }
    var stretch = false { didSet { layer.contentsGravity = stretch ? .resize : .resizeAspect; if stretch != oldValue { onLayoutChange?() } } }
    /// Where the frame is drawn inside the view.
    var pictureRect: CGRect {
        guard !stretch, canvas.width > 0, canvas.height > 0 else { return bounds }
        return AVMakeRect(aspectRatio: canvas, insideRect: bounds)
    }
    private var lastFrame: (image: CGImage, bytes: CFData?)?

    func present(_ frame: CGImage) {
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
        layer.contents = frame
    }

    private enum Gesture { case idle, pending(UITouch, CGPoint), pressing, pointer(Int32), twoFinger(last: CGFloat, start: CGFloat, scrolled: Bool) }
    private var gesture = Gesture.idle
    private var wheelTravel: CGFloat = 0
    private static let clickDelay: CFTimeInterval = 0.07
    private static let left: Int32 = 251, right: Int32 = 252

    override init(frame: CGRect) {
        super.init(frame: frame)
        isMultipleTouchEnabled = true
        layer.contentsGravity = .resizeAspect
        layer.magnificationFilter = .linear
        addGestureRecognizer(UIHoverGestureRecognizer(target: self, action: #selector(hover(_:))))
        let scroll = UIPanGestureRecognizer(target: self, action: #selector(trackpadScroll(_:)))
        scroll.allowedScrollTypesMask = .all; scroll.maximumNumberOfTouches = 0 // trackpad and mouse wheel only
        addGestureRecognizer(scroll)
        isAccessibilityElement = true; accessibilityLabel = "Pantalla del juego"
    }
    required init?(coder: NSCoder) { fatalError() }

    func gamePoint(_ p: CGPoint) -> (Double, Double) {
        let w = bounds.width, h = bounds.height
        guard w > 0, h > 0 else { return (0, 0) }
        if stretch { return (Double(p.x * canvas.width / w), Double(p.y * canvas.height / h)) }
        let s = min(w / canvas.width, h / canvas.height)
        let ox = (w - canvas.width * s) / 2, oy = (h - canvas.height * s) / 2
        return (Double((p.x - ox) / s), Double((p.y - oy) / s))
    }
    private func move(_ touch: UITouch) { let p = gamePoint(touch.location(in: self)); onMove?(p.0, p.1) }

    @objc func hover(_ recognizer: UIHoverGestureRecognizer) {
        let p = gamePoint(recognizer.location(in: self)); onMove?(p.0, p.1)
    }
    @objc func trackpadScroll(_ recognizer: UIPanGestureRecognizer) {
        if recognizer.state == .began { wheelTravel = 0 }
        wheel(recognizer.translation(in: self).y - wheelTravel)
        wheelTravel = recognizer.translation(in: self).y
    }
    /// 40 points of travel make one wheel notch, like a Mac trackpad.
    private var wheelRemainder: CGFloat = 0
    private func wheel(_ delta: CGFloat) {
        wheelRemainder += delta
        let notches = (wheelRemainder / 40).rounded(.towardZero)
        if notches != 0 { wheelRemainder -= notches * 40; onWheel?(Int32(notches)) }
    }

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        if let retry = onTapWithoutGame { retry(); return }
        onTouch?()
        let all = event?.allTouches?.filter { $0.phase != .ended && $0.phase != .cancelled } ?? touches
        guard let touch = touches.first else { return }
        switch gesture {
        case .idle where touch.type == .indirectPointer:
            // A trackpad or mouse click: no gesture to wait for.
            let button = event?.buttonMask.contains(.secondary) == true ? Self.right : Self.left
            move(touch); onKey?(button, true); gesture = .pointer(button)
        case .idle:
            move(touch); gesture = .pending(touch, touch.location(in: self))
            DispatchQueue.main.asyncAfter(deadline: .now() + Self.clickDelay) { [weak self] in self?.pressIfPending(touch) }
        case .pending where all.count >= 2:
            wheelRemainder = 0; let c = centroid(all); gesture = .twoFinger(last: c, start: c, scrolled: false)
        default: break
        }
    }
    private func pressIfPending(_ touch: UITouch) {
        if case .pending(let pending, _) = gesture, pending === touch { onKey?(Self.left, true); gesture = .pressing }
    }
    private func centroid(_ touches: Set<UITouch>) -> CGFloat {
        touches.isEmpty ? 0 : touches.map { $0.location(in: self).y }.reduce(0, +) / CGFloat(touches.count)
    }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        switch gesture {
        case .pending(let touch, let start):
            let p = touch.location(in: self)
            move(touch)
            // A finger that slides before the click delay is a drag: press now so sliders follow it.
            if hypot(p.x - start.x, p.y - start.y) > 8 { onKey?(Self.left, true); gesture = .pressing }
        case .pressing, .pointer:
            if let touch = touches.first { move(touch) }
        case .twoFinger(let last, let start, let scrolled):
            let all = event?.allTouches?.filter { $0.phase != .ended && $0.phase != .cancelled } ?? touches
            let now = centroid(all)
            wheel(now - last)
            gesture = .twoFinger(last: now, start: start, scrolled: scrolled || abs(now - start) > 12)
        case .idle: break
        }
    }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) { finish(touches, event, cancelled: false) }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) { finish(touches, event, cancelled: true) }
    private func finish(_ touches: Set<UITouch>, _ event: UIEvent?, cancelled: Bool) {
        let remaining = event?.allTouches?.filter { $0.phase != .ended && $0.phase != .cancelled && !touches.contains($0) } ?? []
        guard remaining.isEmpty else { return }
        switch gesture {
        case .pending(let touch, _):
            move(touch)
            // The engine keeps a press and a release that land in the same frame, so a quick tap still counts.
            if !cancelled { onKey?(Self.left, true); onKey?(Self.left, false) }
        case .pressing:
            if let touch = touches.first { move(touch) }
            onKey?(Self.left, false)
        case .pointer(let button):
            if let touch = touches.first { move(touch) }
            onKey?(button, false)
        case .twoFinger(_, _, let scrolled):
            if !scrolled && !cancelled { onKey?(Self.right, true); onKey?(Self.right, false) }
        case .idle: break
        }
        gesture = .idle
    }
}
