@testable import Organic_Maps__Debug_
import XCTest

final class ShareLinkPickerTests: XCTestCase {
  private final class FakeStorage: ShareLinkStorage {
    var choice: ShareLinkProvider?
  }

  func testAppleMapsIsFirstAndPreselected() {
    let model = ShareLinkPickerModel(storage: FakeStorage())
    XCTAssertEqual(ShareLinkPickerModel.providers, [.appleMaps, .googleMaps, .openStreetMap])
    XCTAssertEqual(model.selected, .appleMaps)
  }

  func testConfirmSharesTheSelectedProviderWithoutRemembering() {
    let storage = FakeStorage()
    let model = ShareLinkPickerModel(storage: storage)
    model.select(.googleMaps)
    XCTAssertEqual(model.confirm(), .googleMaps)
    XCTAssertNil(storage.choice)
  }

  func testRememberMyChoiceWritesTheSettingAndSkipsThePickerNextTime() {
    let storage = FakeStorage()
    let model = ShareLinkPickerModel(storage: storage)
    XCTAssertNil(model.rememberedProvider)
    model.select(.openStreetMap)
    model.remember = true
    XCTAssertEqual(model.confirm(), .openStreetMap)
    XCTAssertEqual(storage.choice, .openStreetMap)

    let next = ShareLinkPickerModel(storage: storage)
    XCTAssertEqual(next.rememberedProvider, .openStreetMap)
    var provider: ShareLinkProvider?
    ShareLinkPicker.pick(from: UIViewController(), model: next) { provider = $0 }
    XCTAssertEqual(provider, .openStreetMap)
  }

  func testSettingsRowsStartWithAsk() {
    XCTAssertEqual(ShareLinkOption.settingsOptions,
                   [.ask, .provider(.appleMaps), .provider(.googleMaps), .provider(.openStreetMap)])
    XCTAssertEqual(ShareLinkOption(choice: nil), .ask)
    XCTAssertEqual(ShareLinkOption(choice: .googleMaps).choice, .googleMaps)
    XCTAssertNil(ShareLinkOption.ask.choice)
  }

  func testSettingsRowResetsTheChoiceToAsk() {
    let storage = FakeStorage()
    storage.choice = .googleMaps
    let interactor = ShareLinkSettingsInteractor(storage: storage)
    interactor.handle(.didSelect(.ask))
    XCTAssertNil(storage.choice)
    interactor.handle(.didSelect(.provider(.appleMaps)))
    XCTAssertEqual(storage.choice, .appleMaps)
  }

  func testCoreSettingReadsMissingOrUnknownAsAsk() {
    let storage = CoreShareLinkStorage()
    storage.choice = nil
    XCTAssertNil(storage.choice)
    storage.choice = .googleMaps
    XCTAssertEqual(storage.choice, .googleMaps)
    storage.choice = nil
    XCTAssertNil(storage.choice)
  }
}
