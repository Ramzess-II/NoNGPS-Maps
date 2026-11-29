final class SearchBookmarkCell: MWMTableViewCell {
  private enum Constants {
    static let iconSize: CGFloat = 28
  }

  override init(style _: UITableViewCell.CellStyle, reuseIdentifier: String?) {
    super.init(style: .subtitle, reuseIdentifier: reuseIdentifier)
    setStyle(.defaultTableViewCell)
  }

  @available(*, unavailable)
  required init?(coder _: NSCoder) {
    fatalError("init(coder:) has not been implemented")
  }

  func configure(with bookmark: SearchBookmark) {
    imageView?.image = bookmark.image(size: Constants.iconSize)
    textLabel?.text = bookmark.name
    textLabel?.setFontStyleAndApply(.regular17, color: .blackPrimary)
    let distance = bookmark.distance.map { DistanceFormatter.distanceString(fromMeters: $0) }
    detailTextLabel?.text = [distance, bookmark.listName].compactMap { $0 }.joined(separator: " • ")
    detailTextLabel?.setFontStyleAndApply(.regular14, color: .blackSecondary)
  }
}

/// The title of the bookmarks section above the search results.
final class SearchBookmarksTitleCell: MWMTableViewCell {
  override init(style _: UITableViewCell.CellStyle, reuseIdentifier: String?) {
    super.init(style: .default, reuseIdentifier: reuseIdentifier)
    setStyle(.defaultTableViewCell)
    selectionStyle = .none
    textLabel?.text = L("bookmarks")
    textLabel?.setFontStyleAndApply(.semibold14, color: .blackSecondary)
  }

  @available(*, unavailable)
  required init?(coder _: NSCoder) {
    fatalError("init(coder:) has not been implemented")
  }
}

/// The "+N more" row under the nearest branch of a brand: it opens the other branches.
final class SearchMoreCell: MWMTableViewCell {
  override init(style _: UITableViewCell.CellStyle, reuseIdentifier: String?) {
    super.init(style: .default, reuseIdentifier: reuseIdentifier)
    setStyle(.defaultTableViewCell)
    indentationLevel = 4
  }

  @available(*, unavailable)
  required init?(coder _: NSCoder) {
    fatalError("init(coder:) has not been implemented")
  }

  func configure(foldedCount: UInt) {
    textLabel?.text = String(format: L("nogps_search_more"), foldedCount)
    textLabel?.setFontStyleAndApply(.regular17, color: .linkBlue)
  }
}
