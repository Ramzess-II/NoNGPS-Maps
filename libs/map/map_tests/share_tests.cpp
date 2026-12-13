#include "testing/testing.hpp"

#include "map/share.hpp"

#include "indexer/feature_meta.hpp"

#include "platform/settings.hpp"

#include <string>

namespace share_tests
{
using namespace share;
using feature::Metadata;

Strings TestStrings()
{
  return {"I am here on NonGPS Maps", "Open in Another App", "Get NonGPS Maps"};
}

// Counts non-overlapping occurrences of |what| in |where|.
size_t Count(std::string const & where, std::string const & what)
{
  size_t count = 0;
  for (size_t p = where.find(what); p != std::string::npos; p = where.find(what, p + what.size()))
    ++count;
  return count;
}

UNIT_TEST(Share_Build_Poi)
{
  Place place;
  place.m_name = "Eiffel Tower";
  place.m_typeLabel = "Tourist attraction";
  place.m_address = "Champ de Mars, 5 Av. Anatole France";
  place.m_ll = {48.858093, 2.294694};
  place.m_zoom = 16;
  place.m_fields = {{Metadata::FMD_OPEN_HOURS, "Mo-Su 09:00-00:00"},
                    {Metadata::FMD_PHONE_NUMBER, "+33 1 11; +3322"},
                    {Metadata::FMD_WEBSITE, "https://toureiffel.paris; menu.toureiffel.paris"}};

  Result const r = Build(place, TestStrings(), LinkProvider::OpenStreetMap);

  // An OpenStreetMap link: it opens in a browser for everyone and in the app for its users.
  TEST_EQUAL(r.m_url, "https://www.openstreetmap.org/?mlat=48.858093&mlon=2.294694#map=16/48.858093/2.294694", ());
  TEST_EQUAL(r.m_subjectBasis, "Eiffel Tower", ());
  TEST(!r.m_isMyPosition, ());

  // Plain body: name, address, coordinates, links (no metadata, no geo:).
  TEST_EQUAL(r.m_text,
             "Eiffel Tower\nChamp de Mars, 5 Av. Anatole France\n"
             "48.858093, 2.294694\nhttps://www.openstreetmap.org/?mlat=48.858093&mlon=2.294694"
             "#map=16/48.858093/2.294694",
             ());

  // HTML body: heading, type, address, metadata (multiple phones), action links, coordinates.
  TEST(r.m_html.find("<b>Eiffel Tower</b>") != std::string::npos, (r.m_html));
  TEST(r.m_html.find("Tourist attraction") != std::string::npos, (r.m_html));
  TEST(r.m_html.find("Mo-Su 09:00-00:00") != std::string::npos, (r.m_html));
  // A tel: uri must not contain spaces, while the displayed number keeps them.
  TEST(r.m_html.find("<a href=\"tel:+33111\">+33 1 11</a>") != std::string::npos, (r.m_html));
  TEST(r.m_html.find("<a href=\"tel:+3322\">+3322</a>") != std::string::npos, (r.m_html));
  TEST(r.m_html.find("<a href=\"https://toureiffel.paris\">toureiffel.paris</a>") != std::string::npos, (r.m_html));
  TEST(r.m_html.find("<a href=\"https://menu.toureiffel.paris\">menu.toureiffel.paris</a>") != std::string::npos,
       (r.m_html));
  TEST(r.m_html.find(">OpenStreetMap</a>") != std::string::npos, (r.m_html));
  TEST(r.m_html.find("maps.apple.com") == std::string::npos, (r.m_html));
  TEST(r.m_html.find("<a href=\"geo:") != std::string::npos, (r.m_html));
  TEST(r.m_html.find("https://github.com/Ramzess-II/NoNGPS-Maps") != std::string::npos, (r.m_html));
}

UNIT_TEST(Share_Build_MyPosition)
{
  Place place;
  place.m_isMyPosition = true;
  place.m_address = "5 Av. Anatole France";
  place.m_ll = {48.858093, 2.294694};
  place.m_zoom = 17;

  Result const r = Build(place, TestStrings(), LinkProvider::OpenStreetMap);

  // No name in the link; the my-position heading is used instead.
  TEST_EQUAL(r.m_url, "https://www.openstreetmap.org/?mlat=48.858093&mlon=2.294694#map=17/48.858093/2.294694", ());
  // No name, so the subject basis falls back to the address.
  TEST_EQUAL(r.m_subjectBasis, "5 Av. Anatole France", ());
  TEST_EQUAL(r.m_text,
             "I am here on NonGPS Maps\n5 Av. Anatole France\n"
             "48.858093, 2.294694\nhttps://www.openstreetmap.org/?mlat=48.858093&mlon=2.294694"
             "#map=17/48.858093/2.294694",
             ());
  TEST(r.m_html.find("<b>I am here on NonGPS Maps</b>") != std::string::npos, (r.m_html));
  TEST(r.m_isMyPosition, ());
}

// place_page::Info shows the address as the title of an unnamed building (SetTitlesAndSubtitle),
// keeping the address itself set - it must not be shared twice.
UNIT_TEST(Share_Build_UnnamedBuilding)
{
  Place place;
  place.m_name = "5 Avenue Anatole France";
  place.m_address = place.m_name;
  place.m_ll = {48.858093, 2.294694};
  place.m_zoom = 17;

  Result const r = Build(place, TestStrings(), LinkProvider::OpenStreetMap);
  TEST_EQUAL(r.m_text,
             "5 Avenue Anatole France\n48.858093, 2.294694\nhttps://www.openstreetmap.org/?mlat=48.858093&mlon=2.294694"
             "#map=17/48.858093/2.294694",
             ());
  TEST_EQUAL(Count(r.m_html, "5 Avenue Anatole France"), 1, (r.m_html));
}

// place_page::Info shows the coordinates as the subtitle of an unmatched map point
// (SetCustomNameWithCoordinates) - the body prints them on its own line instead.
UNIT_TEST(Share_Build_UnknownPlace)
{
  Place place;
  place.m_typeLabel = "48.858093, 2.294694";
  place.m_address = "Champ de Mars";
  place.m_ll = {48.858093, 2.294694};
  place.m_zoom = 17;

  Result const r = Build(place, TestStrings(), LinkProvider::OpenStreetMap);
  TEST_EQUAL(r.m_text,
             "Champ de Mars\n48.858093, 2.294694\nhttps://www.openstreetmap.org/?mlat=48.858093&mlon=2.294694"
             "#map=17/48.858093/2.294694",
             ());
  TEST_EQUAL(Count(r.m_html, "48.858093, 2.294694"), 1, (r.m_html));
}

// Tapping water or an area with no downloaded map gives a place with nothing but coordinates:
// no name, no type, no address and no metadata - the mail must not open with an empty line.
UNIT_TEST(Share_Build_BareMapPoint)
{
  Place place;
  place.m_typeLabel = "48.858093, 2.294694";
  place.m_ll = {48.858093, 2.294694};
  place.m_zoom = 17;

  Result const r = Build(place, TestStrings(), LinkProvider::OpenStreetMap);
  TEST_EQUAL(r.m_text,
             "48.858093, 2.294694\nhttps://www.openstreetmap.org/?mlat=48.858093&mlon=2.294694"
             "#map=17/48.858093/2.294694",
             ());
  TEST(r.m_subjectBasis.empty(), (r.m_subjectBasis));
  TEST(!r.m_html.starts_with("<br>"), (r.m_html));
  TEST(r.m_html.starts_with("<a href="), (r.m_html));
}

// URL schemes are case-insensitive, and OSM website tags are not normalized on import.
UNIT_TEST(Share_Build_UpperCaseWebsiteScheme)
{
  Place place;
  place.m_name = "Cafe";
  place.m_ll = {1.0, 2.0};
  place.m_zoom = 15;
  place.m_fields = {{Metadata::FMD_WEBSITE, "HTTP://example.com"}};

  Result const r = Build(place, TestStrings(), LinkProvider::OpenStreetMap);
  TEST(r.m_html.find("<a href=\"HTTP://example.com\">example.com</a>") != std::string::npos, (r.m_html));
  TEST(r.m_html.find("https://HTTP://") == std::string::npos, (r.m_html));
}

UNIT_TEST(Share_Build_HtmlEscaping)
{
  Place place;
  place.m_name = "Ben & Jerry's <ice>";
  place.m_ll = {1.0, 2.0};
  place.m_zoom = 15;

  Result const r = Build(place, TestStrings(), LinkProvider::AppleMaps);
  TEST(r.m_html.find("<b>Ben &amp; Jerry's &lt;ice&gt;</b>") != std::string::npos, (r.m_html));
  // The name is a query value: its & must not start a new parameter of the Apple Maps link.
  TEST(r.m_text.find("https://maps.apple.com/?ll=1.000000,2.000000&q=Ben%20%26%20Jerry%27s%20%3Cice%3E") !=
           std::string::npos,
       (r.m_text));
}

// Non-ASCII names are UTF-8: every byte is encoded as two hex digits.
UNIT_TEST(Share_Build_AppleMapsNonAsciiName)
{
  Place place;
  place.m_name = "Кафе";
  place.m_ll = {50.45, 30.52};
  place.m_zoom = 15;

  Result const r = Build(place, TestStrings(), LinkProvider::AppleMaps);
  TEST(r.m_text.ends_with("\nhttps://maps.apple.com/?ll=50.450000,30.520000&q=%D0%9A%D0%B0%D1%84%D0%B5"), (r.m_text));
}

UNIT_TEST(Share_Build_AppleMaps)
{
  Place place;
  place.m_name = "Eiffel Tower";
  place.m_ll = {48.858093, 2.294694};
  place.m_zoom = 16;

  Result const r = Build(place, TestStrings(), LinkProvider::AppleMaps);
  std::string const url = "https://maps.apple.com/?ll=48.858093,2.294694&q=Eiffel%20Tower";
  TEST_EQUAL(r.m_url, url, ());
  TEST_EQUAL(r.m_text, "Eiffel Tower\n48.858093, 2.294694\n" + url, ());
  TEST_EQUAL(
      Count(r.m_html, "<a href=\"https://maps.apple.com/?ll=48.858093,2.294694&amp;q=Eiffel%20Tower\">Apple Maps</a>"),
      1, (r.m_html));
  TEST(r.m_html.find("openstreetmap.org") == std::string::npos, (r.m_html));
  TEST(r.m_html.find("<a href=\"geo:") != std::string::npos, (r.m_html));
}

UNIT_TEST(Share_Build_AppleMapsNoName)
{
  Place place;
  place.m_ll = {48.858093, 2.294694};
  place.m_zoom = 17;

  // No name: the coordinates label the pin.
  Result const r = Build(place, TestStrings(), LinkProvider::AppleMaps);
  TEST_EQUAL(r.m_url, "https://maps.apple.com/?ll=48.858093,2.294694&q=48.858093,2.294694", ());
}

UNIT_TEST(Share_Build_GoogleMaps)
{
  Place place;
  place.m_name = "Eiffel Tower";
  place.m_ll = {48.858093, 2.294694};
  place.m_zoom = 16;

  Result const r = Build(place, TestStrings(), LinkProvider::GoogleMaps);
  // The name stays out of the query: Google would search for it instead of pinning the point.
  std::string const url = "https://www.google.com/maps/search/?api=1&query=48.858093,2.294694";
  TEST_EQUAL(r.m_url, url, ());
  TEST_EQUAL(r.m_text, "Eiffel Tower\n48.858093, 2.294694\n" + url, ());
  TEST_EQUAL(
      Count(r.m_html,
            "<a href=\"https://www.google.com/maps/search/?api=1&amp;query=48.858093,2.294694\">Google Maps</a>"),
      1, (r.m_html));
  TEST(r.m_html.find("maps.apple.com") == std::string::npos, (r.m_html));
}

UNIT_TEST(Share_Build_OpenStreetMap)
{
  Place place;
  place.m_name = "Eiffel Tower";
  place.m_ll = {48.858093, 2.294694};
  place.m_zoom = 16;

  Result const r = Build(place, TestStrings(), LinkProvider::OpenStreetMap);
  std::string const url = "https://www.openstreetmap.org/?mlat=48.858093&mlon=2.294694#map=16/48.858093/2.294694";
  TEST_EQUAL(r.m_url, url, ());
  TEST_EQUAL(r.m_text, "Eiffel Tower\n48.858093, 2.294694\n" + url, ());
  TEST_EQUAL(Count(r.m_html, ">OpenStreetMap</a>"), 1, (r.m_html));
}

UNIT_TEST(Share_LinkProviderSetting)
{
  for (auto const provider : {LinkProvider::AppleMaps, LinkProvider::GoogleMaps, LinkProvider::OpenStreetMap})
    TEST(ParseSettingValue(ToSettingValue(provider)) == provider, ());

  // An unknown value, e.g. from a newer version, reads as "ask".
  TEST(!ParseSettingValue("").has_value(), ());
  TEST(!ParseSettingValue("waze").has_value(), ());
  TEST(!ParseSettingValue("Apple").has_value(), ());

  settings::Delete(settings::kShareLinkProvider);
  TEST(!GetRememberedProvider().has_value(), ());

  SetRememberedProvider(LinkProvider::GoogleMaps);
  TEST(GetRememberedProvider() == LinkProvider::GoogleMaps, ());

  settings::Set(settings::kShareLinkProvider, std::string{"waze"});
  TEST(!GetRememberedProvider().has_value(), ());

  SetRememberedProvider(LinkProvider::OpenStreetMap);
  SetRememberedProvider(std::nullopt);
  TEST(!GetRememberedProvider().has_value(), ());
  std::string unused;
  TEST(!settings::Get(settings::kShareLinkProvider, unused), ());
}
}  // namespace share_tests
