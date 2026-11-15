// Instant typing: while a page's text field has focus, the keyboard box (KeyboardSink) sits over
// it, filled with the field's text, so typed letters show at once. They still go to the page as
// keys (SyncSink), so its scripts see them as usual; when the page has drawn them the box is just
// a copy on top. Not for passwords: there the box stays hidden as before.
using Windows.UI;
using Windows.UI.Xaml;
using Windows.UI.Xaml.Media;

namespace Retrofox
{
    public sealed partial class MainPage
    {
        bool _fieldShown;
        FieldMessage _field;

        // UI thread
        void ApplyField(FieldMessage f)
        {
            if (KeyboardSink.FocusState == FocusState.Unfocused || f.Password)
            {
                HideFieldBox();
                return;
            }
            _field = f;
            if (f.Text != null)
            {
                // Just focused: the box starts with the field's text, caret at the end, and that
                // text counts as already sent
                _clearingSink = true;
                KeyboardSink.Text = f.Text;
                KeyboardSink.SelectionStart = f.Text.Length;
                _clearingSink = false;
                _sinkText = f.Text;
            }
            PlaceFieldBox();
        }

        void PlaceFieldBox()
        {
            var f = _field;
            // While the picture is moved (a pan the engine hasn't drawn yet) the field isn't where
            // the engine said: hide the box until the picture is still
            bool moved = PageShift.X != 0 || PageShift.Y != 0;
            if (f == null || moved || f.Width <= 0 || f.Height <= 0 || _scale <= 0)
            {
                if (_fieldShown)
                    KeyboardSink.Opacity = 0;
                return;
            }
            KeyboardSink.Margin = new Thickness(f.X / _scale, f.Y / _scale, 0, 0);
            KeyboardSink.Width = f.Width / _scale;
            KeyboardSink.Height = f.Height / _scale;
            KeyboardSink.MinWidth = 0;
            KeyboardSink.MinHeight = 0;
            KeyboardSink.Padding = new Thickness(0);
            KeyboardSink.BorderThickness = new Thickness(0);
            KeyboardSink.FontSize = System.Math.Max(8, f.FontPx / _scale);
            KeyboardSink.Background = new SolidColorBrush(Colors.White);
            KeyboardSink.Foreground = new SolidColorBrush(Colors.Black);
            KeyboardSink.Opacity = 1;
            _fieldShown = true;
        }

        // Back to the hidden 2x2 box (keyboard off, a password field, or nothing to show)
        void HideFieldBox()
        {
            _field = null;
            if (!_fieldShown)
                return;
            _fieldShown = false;
            KeyboardSink.Opacity = 0;
            KeyboardSink.Margin = new Thickness(0);
            KeyboardSink.Width = 2;
            KeyboardSink.Height = 2;
        }
    }
}
