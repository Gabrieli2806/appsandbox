using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

namespace AppSandbox.Views;

/// <summary>
/// The quick overview: what App Sandbox does, how to make the first VM, and which extras need something
/// installed first (and how). Shown once on the first start; Settings opens it again.
/// </summary>
internal static class WelcomeDialog
{
    private sealed record Page(string Glyph, string Title, string Text, (string Glyph, string Title, string Text)[] Items);

    private static Page[] Pages() =>
    [
        new("", Loc.Get("Welcome_1Title"), Loc.Get("Welcome_1Text"),
        [
            ("", Loc.Get("Welcome_1aTitle"), Loc.Get("Welcome_1aText")),
            ("", Loc.Get("Welcome_1bTitle"), Loc.Get("Welcome_1bText")),
            ("", Loc.Get("Welcome_1cTitle"), Loc.Get("Welcome_1cText")),
        ]),
        new("", Loc.Get("Welcome_2Title"), Loc.Get("Welcome_2Text"),
        [
            ("", Loc.Get("Welcome_2aTitle"), Loc.Get("Welcome_2aText")),
            ("", Loc.Get("Welcome_2bTitle"), Loc.Get("Welcome_2bText")),
            ("", Loc.Get("Welcome_2cTitle"), Loc.Get("Welcome_2cText")),
        ]),
        new("", Loc.Get("Welcome_3Title"), Loc.Get("Welcome_3Text"),
        [
            ("", Loc.Get("Welcome_3aTitle"), Loc.Get("Welcome_3aText")),
            ("", Loc.Get("Welcome_3bTitle"), Loc.Get("Welcome_3bText")),
            ("", Loc.Get("Welcome_3cTitle"), Loc.Get("Welcome_3cText")),
            ("\uE99A", Loc.Get("Welcome_3dTitle"), Loc.Get("Welcome_3dText")),
            ("\uE714", Loc.Get("Welcome_3eTitle"), Loc.Get("Welcome_3eText")),
        ]),
        new("", Loc.Get("Welcome_4Title"), Loc.Get("Welcome_4Text"),
        [
            ("", Loc.Get("Welcome_4aTitle"), Loc.Get("Welcome_4aText")),
            ("", Loc.Get("Welcome_4bTitle"), Loc.Get("Welcome_4bText")),
            ("", Loc.Get("Welcome_4cTitle"), Loc.Get("Welcome_4cText")),
        ]),
    ];

    /// <summary>On the first start only (not when started by a VM shortcut).</summary>
    public static async Task ShowFirstTimeAsync()
    {
        if (UiSettings.Current.WelcomeShown) return;
        await ShowAsync();
    }

    public static async Task ShowAsync(int start = 0, bool save = true)
    {
        var pages = Pages();
        int index = Math.Clamp(start, 0, pages.Length - 1);

        var body = new StackPanel { Spacing = 16, MinWidth = 440 };
        var pips = new PipsPager
        {
            NumberOfPages = pages.Length,
            HorizontalAlignment = HorizontalAlignment.Center,
            PreviousButtonVisibility = PipsPagerButtonVisibility.Collapsed,
            NextButtonVisibility = PipsPagerButtonVisibility.Collapsed,
        };
        var dialog = new ContentDialog
        {
            Content = new ScrollViewer { Content = body, VerticalScrollBarVisibility = ScrollBarVisibility.Auto },
            CloseButtonText = Loc.Get("Welcome_Skip"),
            DefaultButton = ContentDialogButton.Primary,
        };

        void Render()
        {
            var page = pages[index];
            dialog.Title = page.Title;
            dialog.PrimaryButtonText = Loc.Get(index == pages.Length - 1 ? "Welcome_Done" : "Welcome_Next");
            dialog.SecondaryButtonText = index > 0 ? Loc.Get("Welcome_Back") : "";
            dialog.CloseButtonText = index == pages.Length - 1 ? "" : Loc.Get("Welcome_Skip");
            body.Children.Clear();
            body.Children.Add(new TextBlock { Text = page.Text, TextWrapping = TextWrapping.Wrap });
            foreach (var (glyph, title, text) in page.Items) body.Children.Add(Row(glyph, title, text));
            body.Children.Add(pips);
            pips.SelectedPageIndex = index;
        }

        pips.SelectedIndexChanged += (_, _) =>
        {
            if (pips.SelectedPageIndex != index && pips.SelectedPageIndex >= 0) { index = pips.SelectedPageIndex; Render(); }
        };
        dialog.PrimaryButtonClick += (_, args) =>
        {
            if (index < pages.Length - 1) { args.Cancel = true; index++; Render(); }
        };
        dialog.SecondaryButtonClick += (_, args) =>
        {
            args.Cancel = true;
            if (index > 0) { index--; Render(); }
        };

        Render();
        await Dialogs.ShowAsync(dialog);
        if (!save) return;
        UiSettings.Current.WelcomeShown = true;
        UiSettings.Current.Save();
    }

    private static Grid Row(string glyph, string title, string text)
    {
        var row = new Grid { ColumnSpacing = 12 };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        row.ColumnDefinitions.Add(new ColumnDefinition());
        var icon = new FontIcon { Glyph = glyph, FontSize = 18, VerticalAlignment = VerticalAlignment.Top, Margin = new Thickness(0, 2, 0, 0) };
        var words = new StackPanel { Spacing = 2 };
        words.Children.Add(new TextBlock { Text = title, Style = (Style)Application.Current.Resources["BodyStrongTextBlockStyle"], TextWrapping = TextWrapping.Wrap });
        words.Children.Add(new TextBlock
        {
            Text = text,
            TextWrapping = TextWrapping.Wrap,
            Foreground = (Brush)Application.Current.Resources["TextFillColorSecondaryBrush"],
        });
        Grid.SetColumn(words, 1);
        row.Children.Add(icon);
        row.Children.Add(words);
        return row;
    }
}
