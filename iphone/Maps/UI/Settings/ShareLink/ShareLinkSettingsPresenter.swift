final class ShareLinkSettingsPresenter {
  private weak var viewController: ShareLinkSettingsViewController?

  init(viewController: ShareLinkSettingsViewController) {
    self.viewController = viewController
  }

  func present(_ state: ShareLinkSettingsState,
               animatingDifferences: Bool = true) {
    viewController?.display(SettingsViewModel(title: RootSettings.shareLinkProvider.title,
                                              sections: sections(from: state),
                                              animatingDifferences: animatingDifferences))
  }

  private func sections(from state: ShareLinkSettingsState) -> [ShareLinkSettingsSectionViewModel] {
    [
      SettingsSectionViewModel(section: .options,
                               items: ShareLinkOption.settingsOptions.map { item($0, state: state) }),
    ]
  }

  private func item(_ option: ShareLinkOption, state: ShareLinkSettingsState) -> ShareLinkSettingsItemViewModel {
    SettingsItemViewModel(item: option,
                          title: option.title,
                          kind: .selectable(isSelected: option == state.option))
  }
}
