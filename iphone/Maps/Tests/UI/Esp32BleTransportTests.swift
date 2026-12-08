@testable import Organic_Maps__Debug_
import XCTest

final class Esp32BleTransportTests: XCTestCase {
  private func end(heard: Bool = false, known: Bool = true, closedTry: Bool = false, worked: Bool = false,
                   linkedFor: TimeInterval? = 4, silent: Int = 0, since: TimeInterval = 10, lost: Bool = false,
                   delay: TimeInterval = 2) -> Esp32BleTransport.ConnectionEnd {
    Esp32BleTransport.afterConnection(heard: heard, known: known, closedTry: closedTry, worked: worked,
                                      linkedFor: linkedFor, silentConnections: silent, sinceLastSilent: since,
                                      bondLost: lost, retryDelay: delay)
  }

  /// The user asked for the assembly mode: a connection of the bench ends without data and no pairing is blamed.
  func testAssemblyConnectionWithoutDataIsNeitherPairingFailureNorSilent() {
    let normal = Esp32BleTransport.afterConnection(
      heard: false, known: false, closedTry: false, worked: true, linkedFor: 4, silentConnections: 0,
      sinceLastSilent: 10, bondLost: false, retryDelay: 2
    )
    XCTAssertTrue(normal.pairingFailed)
    let assembly = Esp32BleTransport.afterConnection(
      heard: false, known: false, closedTry: false, worked: true, linkedFor: 4, silentConnections: 0,
      sinceLastSilent: 10, bondLost: false, retryDelay: 2, assembly: true
    )
    XCTAssertFalse(assembly.pairingFailed)
    XCTAssertFalse(assembly.isSilent)
    XCTAssertEqual(assembly.retryDelay, 2)
  }

  /// Bit 3 of the flags of BLE-13: the company, the version, the flags and the id.
  func testAssemblyBoxIsToldByBit3OfItsFlags() {
    let flags = { (flags: UInt8) in Esp32BleTransport.isAssemblyBox(manufacturerData: Data([0xFF, 0xFF, 2, flags] + Array("C47D".utf8))) }
    XCTAssertTrue(flags(1 << 3))
    XCTAssertTrue(flags(1 | 1 << 3))
    XCTAssertFalse(flags(1 | 1 << 2))
    XCTAssertFalse(Esp32BleTransport.isAssemblyBox(manufacturerData: Data([0xFF, 0xFF, 2])))
    XCTAssertFalse(Esp32BleTransport.isAssemblyBox(manufacturerData: Data([0x4C, 0x00, 2, 1 << 3])))
  }

  /// The nearest of the boxes of the bench is taken: the strongest signal.
  func testNearestAssemblyBoxHasTheStrongestSignal() {
    XCTAssertTrue(Esp32BleTransport.isNearer(-60, than: nil))
    XCTAssertTrue(Esp32BleTransport.isNearer(-60, than: -70))
    XCTAssertFalse(Esp32BleTransport.isNearer(-70, than: -60))
    XCTAssertFalse(Esp32BleTransport.isNearer(-60, than: -60))
  }

  func testBoxIdIsTakenFromTheName() {
    XCTAssertEqual(Esp32BleTransport.boxId(name: "NonGPS-C47D"), "C47D")
    XCTAssertNil(Esp32BleTransport.boxId(name: "NoGPS-C47D"))
    XCTAssertNil(Esp32BleTransport.boxId(name: "ELM327"))
    XCTAssertNil(Esp32BleTransport.boxId(name: nil))
  }

  /// BLE-13, version 2: CoreBluetooth gives the company too, then the version, the flags and the four characters.
  func testBoxIdIsTakenFromTheManufacturerData() {
    let id = { (bytes: [UInt8]) in Esp32BleTransport.boxId(manufacturerData: Data(bytes)) }
    XCTAssertEqual(id([0xFF, 0xFF, 2, 1] + Array("C47D".utf8)), "C47D")
    XCTAssertEqual(id([0xFF, 0xFF, 2, 5] + Array("42FD".utf8) + [9]), "42FD")
    // Version 1 had no id, a short record, another company or a broken id give none.
    XCTAssertNil(id([0xFF, 0xFF, 1, 1]))
    XCTAssertNil(id([0xFF, 0xFF, 1, 1] + Array("C47D".utf8)))
    XCTAssertNil(id([0xFF, 0xFF, 2, 1] + Array("C47".utf8)))
    XCTAssertNil(id([0x4C, 0x00, 2, 1] + Array("C47D".utf8)))
    XCTAssertNil(id([0xFF, 0xFF, 2, 1, 0x43, 0x34, 0x00, 0x44]))
    XCTAssertNil(id([0xFF, 0xFF, 2, 1] + Array("C4-D".utf8)))
  }

  func testSixthSilentConnectionGivesTheHintAndSearchesOnceAMinute() {
    let fifth = end(silent: 4)
    XCTAssertEqual(fifth.silentConnections, 5)
    XCTAssertFalse(fifth.bondLost)
    XCTAssertEqual(fifth.retryDelay, 4)
    let sixth = end(silent: 5)
    XCTAssertEqual(sixth.silentConnections, 6)
    XCTAssertTrue(sixth.bondLost)
    XCTAssertFalse(sixth.pairingFailed)
    XCTAssertEqual(sixth.retryDelay, 60)
    // Still silent: the hint stays, the search goes on.
    let seventh = end(silent: 6, lost: true, delay: 60)
    XCTAssertTrue(seventh.bondLost)
    XCTAssertEqual(seventh.retryDelay, 60)
  }

  func testHeardConnectionIsNotSilent() {
    let result = end(heard: true, worked: true, silent: 3, lost: true, delay: 60)
    XCTAssertFalse(result.isSilent)
    XCTAssertEqual(result.retryDelay, 2)
    // The caller drops the hint when the box is heard.
  }

  func testShortConnectionIsNotCounted() {
    let result = end(linkedFor: 2.9, silent: 2)
    XCTAssertFalse(result.isSilent)
    XCTAssertEqual(result.silentConnections, 2)
    XCTAssertFalse(end(linkedFor: nil).isSilent)
  }

  func testSilentConnectionsFarApartStartAgain() {
    let result = end(silent: 5, since: 181)
    XCTAssertEqual(result.silentConnections, 1)
    XCTAssertFalse(result.bondLost)
  }

  /// The box slept for more than 3 min and is still silent: the count starts again, the hint stays.
  func testTheHintStaysThroughAGapWithoutData() {
    let result = end(silent: 6, since: 181, lost: true, delay: 60)
    XCTAssertEqual(result.silentConnections, 1)
    XCTAssertTrue(result.bondLost)
    XCTAssertEqual(result.retryDelay, 60)
  }

  func testNewBoxWithoutDataIsAFailedPairing() {
    XCTAssertTrue(end(known: false).pairingFailed)
    XCTAssertFalse(end(known: false, linkedFor: 1).pairingFailed)
  }

  func testClosedTryIsNeitherFailedNorSilent() {
    let result = end(known: false, closedTry: true)
    XCTAssertFalse(result.pairingFailed)
    XCTAssertFalse(result.isSilent)
  }

  /// The hint is shown and a search connection of the box is open, so Try again drops it and searches at once. A link
  /// without the hint is kept.
  func testTryAgainDropsTheSearchConnectionOfTheLostBox() {
    XCTAssertTrue(Esp32BleTransport.retrySearches(isOpen: true, hasConnection: true, bondLost: true))
    XCTAssertTrue(Esp32BleTransport.retrySearches(isOpen: true, hasConnection: false, bondLost: true))
    XCTAssertTrue(Esp32BleTransport.retrySearches(isOpen: true, hasConnection: false, bondLost: false))
    XCTAssertFalse(Esp32BleTransport.retrySearches(isOpen: true, hasConnection: true, bondLost: false))
    XCTAssertFalse(Esp32BleTransport.retrySearches(isOpen: false, hasConnection: false, bondLost: true))
  }

  private func found(known: Bool = false, open: Bool = true, phones: Bool = false, forgotten: Bool = false,
                     adds: Bool = false, cars: Bool = true, knownBoxes: Bool = false, since: TimeInterval = 5,
                     tried: Bool = false) -> Esp32BleTransport.FoundBox {
    Esp32BleTransport.foundBox(known: known, pairingOpen: open, hasPhones: phones, forgotten: forgotten,
                               addsCar: adds, hasCars: cars, hasKnownBoxes: knownBoxes, sinceSearchStart: since,
                               tried: tried)
  }

  func testKnownBoxIsConnected() {
    XCTAssertEqual(found(known: true, open: false), .connect)
  }

  func testNewBoxWithOpenWindowIsTakenAfterThreeSeconds() {
    XCTAssertEqual(found(knownBoxes: true, since: 2.9), .wait)
    XCTAssertEqual(found(knownBoxes: true, since: 3), .connect)
    XCTAssertEqual(found(knownBoxes: false, since: 0), .connect)
    XCTAssertEqual(found(adds: true, knownBoxes: true, since: 0), .connect)
  }

  func testClosedWindowWithPhonesIsTriedOnceWhenAddingACarOrWithoutCars() {
    XCTAssertEqual(found(open: false, phones: true, adds: true), .connectClosed)
    XCTAssertEqual(found(open: false, phones: true, cars: false), .connectClosed)
    XCTAssertEqual(found(open: false, phones: true, adds: true, tried: true), .skip)
  }

  func testClosedWindowIsOnlyHintedOtherwise() {
    XCTAssertEqual(found(open: false, phones: true), .skip)
    XCTAssertEqual(found(open: false, phones: false, adds: true), .skip)
    XCTAssertEqual(found(open: false, phones: false, cars: false), .skip)
  }

  /// The box of a forgotten car keeps the pairing: without the window it is not tried, so the car doesn't come back
  /// by itself (#325). Adding a car takes it at once, as on Android.
  func testForgottenBoxWithoutCarsNeedsThePairingWindow() {
    XCTAssertEqual(found(open: false, phones: true, forgotten: true, cars: false), .skip)
    XCTAssertEqual(found(open: false, phones: true, forgotten: true, adds: true), .connectClosed)
    XCTAssertEqual(found(open: true, phones: true, forgotten: true, cars: false), .connect)
  }
}
