enum ShareLinkSettingsSection: String {
  case options
}

/// A row of the setting "Map links in shared places": the remembered map, or none to ask every time.
enum ShareLinkOption: Hashable {
  case ask
  case provider(ShareLinkProvider)

  static let settingsOptions: [ShareLinkOption] = [.ask] + ShareLinkPickerModel.providers.map { .provider($0) }

  init(choice: ShareLinkProvider?) {
    self = choice.map { .provider($0) } ?? .ask
  }

  var choice: ShareLinkProvider? {
    switch self {
    case .ask: return nil
    case .provider(let provider): return provider
    }
  }

  var title: String {
    switch self {
    case .ask: return L("share_link_ask")
    case .provider(let provider): return provider.title
    }
  }
}

struct ShareLinkSettingsState {
  let option: ShareLinkOption
}

typealias ShareLinkSettingsViewController = SettingsViewController<ShareLinkSettingsSection, ShareLinkOption>
typealias ShareLinkSettingsSectionViewModel = SettingsSectionViewModel<ShareLinkSettingsSection, ShareLinkOption>
typealias ShareLinkSettingsItemViewModel = SettingsItemViewModel<ShareLinkOption>
