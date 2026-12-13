@testable import Organic_Maps__Debug_
import XCTest

final class OpenInApplicationTests: XCTestCase {
  func testAppleMapsComesFirstThenOsm() {
    let apps = OpenInApplication.sorted(OpenInApplication.allCases)
    XCTAssertEqual(Array(apps.prefix(2)), [.appleMaps, .osm])
    XCTAssertEqual(Set(apps), Set(OpenInApplication.allCases))
  }

  func testSortedKeepsOnlyTheGivenApps() {
    XCTAssertEqual(OpenInApplication.sorted([.waze, .osm, .googleMaps]), [.osm, .googleMaps, .waze])
  }

  func testAppleMapsLinkEncodesTheName() {
    let coordinates = CLLocationCoordinate2D(latitude: 48.858093, longitude: 2.294694)
    let link = OpenInApplication.appleMaps.linkWith(coordinates: coordinates, zoomLevel: 16,
                                                    destinationName: "Ben & Jerry's #1")
    XCTAssertEqual(link, "https://maps.apple.com/?q=Ben%20%26%20Jerry's%20%231&ll=48.858093,2.294694&z=16")
    let components = URLComponents(string: link)
    XCTAssertEqual(components?.queryItems?.first { $0.name == "q" }?.value, "Ben & Jerry's #1")
  }
}
