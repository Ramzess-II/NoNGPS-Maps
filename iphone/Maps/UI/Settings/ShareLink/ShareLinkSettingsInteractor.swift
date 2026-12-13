final class ShareLinkSettingsInteractor {
  var presenter: ShareLinkSettingsPresenter?

  private let storage: ShareLinkStorage

  init(storage: ShareLinkStorage = CoreShareLinkStorage()) {
    self.storage = storage
  }

  func loadSettings() {
    present(ShareLinkSettingsState(option: ShareLinkOption(choice: storage.choice)),
            animatingDifferences: false)
  }

  private func select(_ option: ShareLinkOption) {
    storage.choice = option.choice
    present(ShareLinkSettingsState(option: option), animatingDifferences: false)
  }

  private func present(_ state: ShareLinkSettingsState, animatingDifferences: Bool = true) {
    presenter?.present(state, animatingDifferences: animatingDifferences)
  }
}

extension ShareLinkSettingsInteractor: SettingsViewControllerInteractor {
  typealias Section = ShareLinkSettingsSection
  typealias Item = ShareLinkOption

  func handle(_ action: SettingsViewControllerAction<ShareLinkOption>) {
    switch action {
    case .didLoad:
      loadSettings()
    case .didSelect(let item):
      select(item)
    default:
      break
    }
  }
}
