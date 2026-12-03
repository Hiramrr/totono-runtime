import UIKit

/// On-screen buttons for the shortcuts the game reads from the keyboard (media/script/system/sys_key.nut),
/// so the iPad needs neither a keyboard nor the hidden two-finger gestures.
///
/// When the 16:9 picture leaves a black band below it (fixed aspect on a 4:3 iPad) the bar sits there with
/// labels and never covers the game. Otherwise it is a column on the right edge that folds into one button
/// and folds again after each use, so it only covers the picture while it is being used.
final class GameToolbar: UIView {
    struct Action {
        let title: String
        let symbol: String
        let key: Int32
        var latching = false
    }
    /// DirectInput scan codes, the same the hardware keyboard sends.
    static let actions: [Action] = [
        .init(title: "Auto", symbol: "play.circle", key: 30),                       // A
        .init(title: "Saltar", symbol: "forward.fill", key: 29, latching: true),     // Ctrl, held while on
        .init(title: "Historial", symbol: "text.bubble", key: 48),                   // B
        .init(title: "Ocultar", symbol: "eye.slash", key: 57),                       // Space
        .init(title: "G. rápido", symbol: "square.and.arrow.down", key: 31),         // S
        .init(title: "C. rápida", symbol: "square.and.arrow.up", key: 38),           // L
        .init(title: "Partidas", symbol: "tray.full", key: 32),                      // D
        .init(title: "Ajustes", symbol: "gearshape", key: 46),                       // C
        .init(title: "Menú", symbol: "line.3.horizontal", key: 50),                  // M
    ]

    var onKey: ((Int32, Bool) -> Void)?
    /// True while the skip button holds Ctrl down.
    private(set) var skipping = false

    private let blur = UIVisualEffectView(effect: UIBlurEffect(style: .systemThinMaterialDark))
    private let stack = UIStackView()
    private var buttons: [UIButton] = []
    private let fold = UIButton(type: .system)
    private let haptic = UIImpactFeedbackGenerator(style: .light)
    private static let foldedKey = "toolbarFolded"

    /// Docked in the letterbox band: labels shown, no folding.
    var docked = false { didSet { if docked != oldValue { refresh() } } }
    private var folded: Bool {
        get { UserDefaults.standard.bool(forKey: Self.foldedKey) }
        set { UserDefaults.standard.set(newValue, forKey: Self.foldedKey); refresh() }
    }

    override init(frame: CGRect) {
        super.init(frame: frame)
        blur.layer.cornerRadius = 18; blur.layer.cornerCurve = .continuous; blur.clipsToBounds = true
        blur.layer.borderWidth = 0.5; blur.layer.borderColor = UIColor.white.withAlphaComponent(0.15).cgColor
        addSubview(blur)
        stack.alignment = .center; stack.spacing = 2
        UserDefaults.standard.register(defaults: [Self.foldedKey: true])
        blur.contentView.addSubview(stack)
        for (index, action) in Self.actions.enumerated() {
            let button = UIButton(configuration: .plain())
            button.tag = index
            button.accessibilityLabel = action.title
            button.addTarget(self, action: #selector(down(_:)), for: .touchDown)
            button.addTarget(self, action: #selector(up(_:)), for: [.touchUpInside, .touchUpOutside, .touchCancel])
            buttons.append(button); stack.addArrangedSubview(button)
        }
        fold.addTarget(self, action: #selector(toggleFold), for: .touchUpInside)
        stack.addArrangedSubview(fold)
        refresh()
    }
    required init?(coder: NSCoder) { fatalError() }

    private func refresh() {
        let showLabels = docked
        let hidden = folded && !docked
        stack.axis = docked ? .horizontal : .vertical
        for (button, action) in zip(buttons, Self.actions) {
            var config = UIButton.Configuration.plain()
            config.image = UIImage(systemName: action.latching && skipping ? "forward.circle.fill" : action.symbol,
                                   withConfiguration: UIImage.SymbolConfiguration(pointSize: showLabels ? 20 : 19, weight: .medium))
            config.imagePlacement = .top; config.imagePadding = 4
            if showLabels {
                var title = AttributedString(action.title); title.font = .systemFont(ofSize: 11, weight: .medium)
                config.attributedTitle = title
            }
            config.baseForegroundColor = action.latching && skipping ? .systemYellow : .white
            config.contentInsets = .init(top: 8, leading: showLabels ? 10 : 9, bottom: 8, trailing: showLabels ? 10 : 9)
            button.configuration = config
            button.isHidden = hidden
        }
        var config = UIButton.Configuration.plain()
        // Folded while skipping, the one visible button says so.
        let symbol = hidden ? (skipping ? "forward.circle.fill" : "ellipsis.circle") : "chevron.right.circle"
        config.image = UIImage(systemName: symbol, withConfiguration: UIImage.SymbolConfiguration(pointSize: 22, weight: .medium))
        config.baseForegroundColor = hidden && skipping ? .systemYellow : UIColor.white.withAlphaComponent(0.85)
        config.contentInsets = .init(top: 8, leading: 9, bottom: 8, trailing: 9)
        fold.configuration = config
        fold.isHidden = docked
        fold.accessibilityLabel = hidden ? "Mostrar botones" : "Ocultar botones"
        setNeedsLayout(); superview?.setNeedsLayout()
    }

    override func sizeThatFits(_ size: CGSize) -> CGSize {
        let inner = stack.systemLayoutSizeFitting(UIView.layoutFittingCompressedSize)
        return CGSize(width: inner.width + 12, height: inner.height + 8)
    }
    override func layoutSubviews() {
        super.layoutSubviews()
        blur.frame = bounds
        stack.frame = bounds.insetBy(dx: 6, dy: 4)
    }

    // Touches between buttons must not fall through to the game as clicks.
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {}
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {}
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {}
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {}

    @objc private func down(_ button: UIButton) {
        let action = Self.actions[button.tag]
        haptic.impactOccurred()
        if action.latching { return }
        stopSkipping()
        onKey?(action.key, true)
    }
    private func foldAfterUse() { if !docked && !folded { folded = true } }
    @objc private func up(_ button: UIButton) {
        let action = Self.actions[button.tag]
        if action.latching {
            if button.isTouchInside { skipping ? stopSkipping() : startSkipping(); foldAfterUse() }
            return
        }
        onKey?(action.key, false)
        if button.isTouchInside { foldAfterUse() }
    }
    private func startSkipping() {
        guard let skip = Self.actions.first(where: \.latching) else { return }
        skipping = true; onKey?(skip.key, true); refresh()
    }
    /// Lets go of Ctrl: from the skip button, any other button, or a touch on the game.
    func stopSkipping() {
        guard skipping, let skip = Self.actions.first(where: \.latching) else { return }
        skipping = false; onKey?(skip.key, false); refresh()
    }
    @objc private func toggleFold() { haptic.impactOccurred(); folded.toggle() }
}
