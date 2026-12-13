/// Where the choice of the map of a shared link is kept: the core setting `ShareLinkProvider`.
protocol ShareLinkStorage: AnyObject {
  var choice: ShareLinkProvider? { get set }
}

final class CoreShareLinkStorage: ShareLinkStorage {
  var choice: ShareLinkProvider? {
    get { Settings.shareLinkProviderChoice().flatMap { ShareLinkProvider(rawValue: $0.uintValue) } }
    set { Settings.setShareLinkProviderChoice(newValue.map { NSNumber(value: $0.rawValue) }) }
  }
}

/// What the sheet "Share a link to" shows and does, apart from the views.
final class ShareLinkPickerModel {
  /// The platform's own map first.
  static let providers: [ShareLinkProvider] = [.appleMaps, .googleMaps, .openStreetMap]

  private let storage: ShareLinkStorage

  private(set) var selected: ShareLinkProvider = ShareLinkPickerModel.providers[0]
  var remember = false

  init(storage: ShareLinkStorage = CoreShareLinkStorage()) {
    self.storage = storage
  }

  /// The provider of an earlier "Remember my choice": the sheet isn't shown then.
  var rememberedProvider: ShareLinkProvider? { storage.choice }

  func select(_ provider: ShareLinkProvider) {
    selected = provider
  }

  /// The provider to share with. It is remembered when the switch is on.
  func confirm() -> ShareLinkProvider {
    if remember {
      storage.choice = selected
    }
    return selected
  }
}

extension ShareLinkProvider {
  /// A brand name, the same in every language.
  var title: String {
    switch self {
    case .appleMaps: return "Apple Maps"
    case .googleMaps: return "Google Maps"
    case .openStreetMap: return "OpenStreetMap"
    @unknown default: return ""
    }
  }
}

enum ShareLinkPicker {
  /// Calls `completion` at once with the remembered provider, else after the user picks one in a sheet.
  /// Never when they dismiss it.
  static func pick(from parent: UIViewController,
                   model: ShareLinkPickerModel = ShareLinkPickerModel(),
                   completion: @escaping (ShareLinkProvider) -> Void) {
    if let provider = model.rememberedProvider {
      completion(provider)
      return
    }
    let picker = ShareLinkPickerViewController(model: model, completion: completion)
    picker.modalPresentationStyle = .pageSheet
    // An action sheet can't hold a switch.
    picker.sheetPresentationController?.detents = [.medium(), .large()]
    parent.present(picker, animated: true)
  }
}

final class ShareLinkPickerViewController: UIViewController {
  private let model: ShareLinkPickerModel
  private let completion: (ShareLinkProvider) -> Void
  private var rowButtons: [ShareLinkProvider: UIButton] = [:]

  init(model: ShareLinkPickerModel, completion: @escaping (ShareLinkProvider) -> Void) {
    self.model = model
    self.completion = completion
    super.init(nibName: nil, bundle: nil)
  }

  @available(*, unavailable)
  required init?(coder _: NSCoder) {
    fatalError("init(coder:) has not been implemented")
  }

  override func viewDidLoad() {
    super.viewDidLoad()
    view.backgroundColor = .systemBackground

    let titleLabel = UILabel()
    titleLabel.text = L("share_link_picker_title")
    titleLabel.font = .preferredFont(forTextStyle: .headline)
    titleLabel.adjustsFontForContentSizeCategory = true
    titleLabel.numberOfLines = 0

    let stack = UIStackView(arrangedSubviews: [titleLabel])
    stack.axis = .vertical
    stack.spacing = 8
    for provider in ShareLinkPickerModel.providers {
      let button = makeRow(provider)
      rowButtons[provider] = button
      stack.addArrangedSubview(button)
    }
    stack.addArrangedSubview(makeRememberRow())
    stack.addArrangedSubview(makeShareButton())
    stack.translatesAutoresizingMaskIntoConstraints = false
    // Large text can make the content taller than the sheet: scroll it.
    let scrollView = UIScrollView()
    scrollView.translatesAutoresizingMaskIntoConstraints = false
    scrollView.addSubview(stack)
    view.addSubview(scrollView)
    let content = scrollView.contentLayoutGuide
    NSLayoutConstraint.activate([
      scrollView.topAnchor.constraint(equalTo: view.safeAreaLayoutGuide.topAnchor),
      scrollView.bottomAnchor.constraint(equalTo: view.bottomAnchor),
      scrollView.leadingAnchor.constraint(equalTo: view.leadingAnchor),
      scrollView.trailingAnchor.constraint(equalTo: view.trailingAnchor),
      stack.topAnchor.constraint(equalTo: content.topAnchor, constant: 24),
      stack.bottomAnchor.constraint(equalTo: content.bottomAnchor, constant: -16),
      stack.leadingAnchor.constraint(equalTo: content.leadingAnchor, constant: 16),
      stack.trailingAnchor.constraint(equalTo: content.trailingAnchor, constant: -16),
      stack.widthAnchor.constraint(equalTo: scrollView.frameLayoutGuide.widthAnchor, constant: -32),
    ])
    updateRows()
  }

  private func makeRow(_ provider: ShareLinkProvider) -> UIButton {
    var configuration = UIButton.Configuration.plain()
    configuration.title = provider.title
    configuration.imagePadding = 12
    configuration.baseForegroundColor = .label
    let button = UIButton(configuration: configuration)
    button.contentHorizontalAlignment = .leading
    button.accessibilityIdentifier = "shareLink.\(provider.title)"
    button.addAction(UIAction { [weak self] _ in
      self?.model.select(provider)
      self?.updateRows()
    }, for: .touchUpInside)
    return button
  }

  private func updateRows() {
    for (provider, button) in rowButtons {
      let selected = provider == model.selected
      button.configuration?.image = UIImage(systemName: selected ? "checkmark.circle.fill" : "circle")
      button.accessibilityTraits = selected ? [.button, .selected] : .button
    }
  }

  private func makeRememberRow() -> UIView {
    let label = UILabel()
    label.text = L("share_link_remember")
    label.font = .preferredFont(forTextStyle: .body)
    label.adjustsFontForContentSizeCategory = true
    label.numberOfLines = 0
    let toggle = UISwitch()
    toggle.accessibilityIdentifier = "shareLink.remember"
    toggle.addAction(UIAction { [weak self, weak toggle] _ in
      self?.model.remember = toggle?.isOn ?? false
    }, for: .valueChanged)
    let row = UIStackView(arrangedSubviews: [label, toggle])
    row.spacing = 12
    row.alignment = .center
    return row
  }

  private func makeShareButton() -> UIButton {
    var configuration = UIButton.Configuration.filled()
    configuration.title = L("share")
    let button = UIButton(configuration: configuration)
    button.accessibilityIdentifier = "shareLink.share"
    button.addAction(UIAction { [weak self] _ in self?.confirm() }, for: .touchUpInside)
    return button
  }

  private func confirm() {
    let provider = model.confirm()
    let completion = completion
    // The share sheet is presented by the same parent: wait until this one is gone.
    dismiss(animated: true) { completion(provider) }
  }
}
