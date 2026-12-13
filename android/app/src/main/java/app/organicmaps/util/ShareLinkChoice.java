package app.organicmaps.util;

import android.content.Context;
import android.view.View;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import androidx.annotation.NonNull;
import androidx.annotation.StringRes;
import app.organicmaps.R;
import app.organicmaps.sdk.util.Config;
import app.organicmaps.sdk.util.ShareLinkProvider;
import com.google.android.material.checkbox.MaterialCheckBox;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.radiobutton.MaterialRadioButton;
import java.util.List;
import java.util.function.Consumer;

// Which map the link in a shared place opens: the remembered choice, or a dialog that asks.
public final class ShareLinkChoice
{
  private ShareLinkChoice() {}

  // The platform's own map first: it is preselected.
  @NonNull
  public static List<ShareLinkProvider> order()
  {
    return List.of(ShareLinkProvider.GOOGLE_MAPS, ShareLinkProvider.APPLE_MAPS, ShareLinkProvider.OPEN_STREET_MAP);
  }

  @StringRes
  public static int nameOf(@NonNull ShareLinkProvider provider)
  {
    return switch (provider)
    {
      case APPLE_MAPS -> R.string.share_link_apple_maps;
      case GOOGLE_MAPS -> R.string.share_link_google_maps;
      case OPEN_STREET_MAP -> R.string.share_link_osm;
    };
  }

  // What a click on "Share" does: the checked provider goes to the core, and is remembered when asked.
  // Returns the provider to share with.
  @NonNull
  public static ShareLinkProvider choose(int checkedIndex, boolean remember, @NonNull Consumer<ShareLinkProvider> store)
  {
    final ShareLinkProvider provider = order().get(checkedIndex);
    if (remember)
      store.accept(provider);
    return provider;
  }

  // Calls |onChosen| at once with the remembered provider, else after the user picked one. Not at all when cancelled.
  public static void ask(@NonNull Context context, @NonNull Consumer<ShareLinkProvider> onChosen)
  {
    final ShareLinkProvider remembered = Config.getShareLinkProvider();
    if (remembered != null)
    {
      onChosen.accept(remembered);
      return;
    }

    // A list of items can't share a dialog with a custom view, so the choices are radio buttons.
    final int padding = context.getResources().getDimensionPixelSize(R.dimen.margin_base_plus);
    final LinearLayout content = new LinearLayout(context);
    content.setOrientation(LinearLayout.VERTICAL);
    content.setPadding(padding, padding / 2, padding, 0);

    final RadioGroup group = new RadioGroup(context);
    final List<ShareLinkProvider> providers = order();
    for (int i = 0; i < providers.size(); i++)
    {
      final RadioButton button = new MaterialRadioButton(context);
      button.setId(View.generateViewId());
      button.setText(nameOf(providers.get(i)));
      group.addView(button);
      if (i == 0)
        group.check(button.getId());
    }
    content.addView(group);

    final CheckBox remember = new MaterialCheckBox(context);
    remember.setText(R.string.share_link_remember);
    content.addView(remember);

    new MaterialAlertDialogBuilder(context, R.style.MwmTheme_AlertDialog)
        .setTitle(R.string.share_link_picker_title)
        .setView(content)
        .setPositiveButton(R.string.share,
                           (dialog, which) -> {
                             final int index = group.indexOfChild(group.findViewById(group.getCheckedRadioButtonId()));
                             onChosen.accept(choose(index, remember.isChecked(), Config::setShareLinkProvider));
                           })
        .setNegativeButton(R.string.cancel, null)
        .show();
  }
}
