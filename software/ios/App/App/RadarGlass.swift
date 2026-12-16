import Capacitor
import QuartzCore
import UIKit

final class RadarBridgeViewController: CAPBridgeViewController {
    override func capacitorDidLoad() {
        super.capacitorDidLoad()
        if #available(iOS 26.0, *) {
            bridge?.registerPluginInstance(RadarGlassPlugin())
        }
    }
}

// Request faster presentation only for a visible motion, never a permanent
// display link. Core Animation still controls the actual rate on each screen.
@MainActor
private func preferInteractiveRate(_ animation: CAAnimation, in view: UIView) {
    guard let maximum = view.window?.windowScene?.screen.maximumFramesPerSecond,
          maximum > 60, !ProcessInfo.processInfo.isLowPowerModeEnabled,
          !UIAccessibility.isReduceMotionEnabled else { return }
    let peak = Float(maximum)
    animation.preferredFrameRateRange = CAFrameRateRange(
        minimum: min(80, peak), maximum: peak, preferred: peak
    )
}

// The web layer owns navigation and profile data. Only localized labels,
// visibility and the selected index cross the bridge.
@available(iOS 26.0, *)
@objc(RadarGlassPlugin)
final class RadarGlassPlugin: CAPPlugin, CAPBridgedPlugin {
    let identifier = "RadarGlassPlugin"
    let jsName = "RadarGlass"
    let pluginMethods: [CAPPluginMethod] = [
        CAPPluginMethod(name: "render", returnType: CAPPluginReturnPromise)
    ]

    private var bar: UIView?
    private var labels: [String] = []
    private var currentMode = ""

    @objc func render(_ call: CAPPluginCall) {
        DispatchQueue.main.async { [weak self] in
            guard let self, let host = self.bridge?.viewController?.view else {
                call.reject("The app view is unavailable")
                return
            }
            let mode = call.getString("mode") ?? "hidden"
            let titles = call.getArray("labels", String.self) ?? []
            let selected = call.getInt("selected") ?? 0
            if mode == "hidden" {
                if let bar = self.bar {
                    self.setVisible(false, for: bar)
                }
                call.resolve()
                return
            }
            guard (mode == "welcome" && titles.count == 2) ||
                    (mode == "tabs" && titles.count == 4 && titles.indices.contains(selected)) else {
                call.reject("Invalid navigation state")
                return
            }
            if self.currentMode != mode || self.labels != titles || self.bar?.superview !== host {
                if let previous = self.bar {
                    self.setVisible(false, for: previous, remove: true)
                }
                self.currentMode = mode
                self.labels = titles
                self.install(in: host, titles: titles, welcome: mode == "welcome")
            }
            if let tabs = self.bar as? RadarTabBar {
                tabs.select(selected)
            }
            if let bar = self.bar {
                self.setVisible(true, for: bar)
            }
            call.resolve()
        }
    }

    @MainActor private func setVisible(_ visible: Bool, for controls: UIView, remove: Bool = false) {
        guard remove || controls.isUserInteractionEnabled != visible else { return }
        controls.isUserInteractionEnabled = visible
        controls.accessibilityElementsHidden = !visible
        let key = "radarVisibility"
        let layer = controls.layer
        let presented = layer.presentation() ?? layer
        let fromY = presented.affineTransform().ty
        let fromAlpha = presented.opacity
        let reduced = UIAccessibility.isReduceMotionEnabled
        controls.alpha = visible ? 1 : 0
        controls.transform = visible || reduced ? .identity : CGAffineTransform(translationX: 0, y: 20)
        if reduced {
            layer.removeAnimation(forKey: key)
            if remove { controls.removeFromSuperview() }
            return
        }
        let move = CABasicAnimation(keyPath: "transform.translation.y")
        move.fromValue = fromY
        move.toValue = controls.transform.ty
        let fade = CABasicAnimation(keyPath: "opacity")
        fade.fromValue = fromAlpha
        fade.toValue = layer.opacity
        let group = CAAnimationGroup()
        group.duration = visible ? 0.33 : 0.18
        move.duration = group.duration
        fade.duration = group.duration
        group.animations = [move, fade]
        group.timingFunction = CAMediaTimingFunction(name: .easeOut)
        if visible {
            group.beginTime = layer.convertTime(CACurrentMediaTime(), from: nil) + 0.08
            group.fillMode = .backwards
        }
        preferInteractiveRate(group, in: controls)
        CATransaction.begin()
        if remove {
            CATransaction.setCompletionBlock { [weak controls] in controls?.removeFromSuperview() }
        }
        layer.add(group, forKey: key)
        CATransaction.commit()
    }

    @MainActor private func install(in host: UIView, titles: [String], welcome: Bool) {
        let action: (Int) -> Void = { [weak self] index in
            self?.notifyListeners("select", data: ["mode": welcome ? "welcome" : "tabs", "index": index])
        }
        let controls: UIView
        if welcome {
            let stack = UIStackView()
            stack.axis = .vertical
            stack.spacing = 10
            stack.distribution = .fillEqually
            for (index, title) in titles.enumerated() {
                var config = index == 0 ? UIButton.Configuration.prominentGlass() : .glass()
                config.title = title
                config.image = UIImage(systemName: index == 0 ? "arrow.right" : "dot.radiowaves.left.and.right")
                config.imagePlacement = .trailing
                config.imagePadding = 10
                config.cornerStyle = .capsule
                let button = UIButton(configuration: config, primaryAction: UIAction { _ in action(index) })
                button.accessibilityIdentifier = index == 0 ? "demoButton" : "setupButton"
                button.titleLabel?.adjustsFontSizeToFitWidth = true
                stack.addArrangedSubview(button)
            }
            controls = stack
        } else {
            controls = RadarTabBar(titles: titles, onSelect: action)
        }
        controls.tintColor = UIColor(red: 0.30, green: 0.20, blue: 0.67, alpha: 1)
        controls.overrideUserInterfaceStyle = .light
        controls.alpha = 0
        controls.isUserInteractionEnabled = false
        controls.transform = CGAffineTransform(translationX: 0, y: 20)
        controls.translatesAutoresizingMaskIntoConstraints = false
        host.addSubview(controls)
        let safe = host.safeAreaLayoutGuide
        let fill = controls.widthAnchor.constraint(equalTo: safe.widthAnchor, constant: welcome ? -44 : -28)
        fill.priority = .defaultHigh
        NSLayoutConstraint.activate([
            fill,
            controls.widthAnchor.constraint(lessThanOrEqualToConstant: welcome ? 420 : 490),
            controls.centerXAnchor.constraint(equalTo: safe.centerXAnchor),
            controls.heightAnchor.constraint(equalToConstant: welcome ? 112 : 70),
            controls.bottomAnchor.constraint(equalTo: safe.bottomAnchor, constant: -9)
        ])
        bar = controls
    }
}

@available(iOS 26.0, *)
private final class RadarTabBar: UIVisualEffectView {
    private let highlight = UIView()
    private let tabs = UIStackView()
    private var selection: NSLayoutConstraint?
    private var selectedIndex: Int?

    init(titles: [String], onSelect: @escaping (Int) -> Void) {
        super.init(effect: UIGlassEffect(style: .regular))
        layer.cornerRadius = 35
        layer.cornerCurve = .continuous
        clipsToBounds = true
        accessibilityIdentifier = "radarTabs"
        highlight.backgroundColor = UIColor.systemIndigo.withAlphaComponent(0.14)
        highlight.layer.cornerRadius = 29
        highlight.isUserInteractionEnabled = false
        highlight.translatesAutoresizingMaskIntoConstraints = false
        contentView.addSubview(highlight)
        tabs.axis = .horizontal
        tabs.distribution = .fillEqually
        tabs.translatesAutoresizingMaskIntoConstraints = false
        contentView.addSubview(tabs)
        let icons = ["dot.radiowaves.left.and.right", "square.stack", "person.2", "person.crop.circle"]
        for (index, title) in titles.enumerated() {
            var config = UIButton.Configuration.plain()
            config.image = UIImage(systemName: icons[index])
            config.preferredSymbolConfigurationForImage = UIImage.SymbolConfiguration(pointSize: 19)
            config.imagePlacement = .top
            config.imagePadding = 4
            config.contentInsets = NSDirectionalEdgeInsets(top: 3, leading: 1, bottom: 3, trailing: 1)
            config.title = title
            config.titleTextAttributesTransformer = UIConfigurationTextAttributesTransformer { attributes in
                var result = attributes
                result.font = .systemFont(ofSize: 11, weight: .medium)
                return result
            }
            let button = UIButton(configuration: config, primaryAction: UIAction { [weak self] _ in
                self?.select(index)
                onSelect(index)
            })
            button.accessibilityIdentifier = "radarTab\(index)"
            button.titleLabel?.numberOfLines = 1
            button.titleLabel?.adjustsFontSizeToFitWidth = true
            button.titleLabel?.minimumScaleFactor = 0.75
            tabs.addArrangedSubview(button)
        }
        NSLayoutConstraint.activate([
            tabs.leadingAnchor.constraint(equalTo: contentView.leadingAnchor, constant: 6),
            tabs.trailingAnchor.constraint(equalTo: contentView.trailingAnchor, constant: -6),
            tabs.topAnchor.constraint(equalTo: contentView.topAnchor, constant: 6),
            tabs.bottomAnchor.constraint(equalTo: contentView.bottomAnchor, constant: -6),
            highlight.widthAnchor.constraint(equalTo: tabs.arrangedSubviews[0].widthAnchor),
            highlight.topAnchor.constraint(equalTo: tabs.topAnchor),
            highlight.bottomAnchor.constraint(equalTo: tabs.bottomAnchor)
        ])
    }

    required init?(coder: NSCoder) { fatalError("RadarTabBar uses programmatic layout") }

    func select(_ index: Int) {
        guard index != selectedIndex else { return }
        let animated = selectedIndex != nil && !UIAccessibility.isReduceMotionEnabled
        selectedIndex = index
        for (position, button) in tabs.arrangedSubviews.enumerated() {
            button.tintColor = position == index ? tintColor : .secondaryLabel
            button.accessibilityTraits = position == index ? [.button, .selected] : .button
        }
        // A second tap can interrupt the previous slide midway between tabs.
        let fromX = (highlight.layer.presentation() ?? highlight.layer).position.x
        selection?.isActive = false
        selection = highlight.centerXAnchor.constraint(equalTo: tabs.arrangedSubviews[index].centerXAnchor)
        selection?.isActive = true
        contentView.layoutIfNeeded()
        let key = "radarSelection"
        highlight.layer.removeAnimation(forKey: key)
        guard animated, fromX != highlight.layer.position.x else { return }
        let slide = CASpringAnimation(keyPath: "position.x")
        slide.fromValue = fromX
        slide.toValue = highlight.layer.position.x
        slide.mass = 1
        slide.stiffness = 400
        slide.damping = 36.4
        slide.duration = 0.38
        preferInteractiveRate(slide, in: self)
        highlight.layer.add(slide, forKey: key)
    }
}
