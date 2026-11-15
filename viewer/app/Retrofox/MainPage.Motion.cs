// Motion from the Metro UI design skill (design/metro-ui-design, section 6): the turnstile for
// full-screen pages (tabs, recent, favorites, settings) and the menus' pressed feedback.
using System;
using Windows.UI.Xaml;
using Windows.UI.Xaml.Controls;
using Windows.UI.Xaml.Input;
using Windows.UI.Xaml.Media;
using Windows.UI.Xaml.Media.Animation;

namespace Retrofox
{
    public sealed partial class MainPage
    {
        // Turnstile in, around the element's left edge: forward from -80 degrees, back from 50,
        // 350 ms with an exponential ease (exponent 6). Opacity snaps; it never fades. Only the
        // page coming in is animated, so the app's state never waits on an animation.
        static void TurnstileIn(params FrameworkElement[] elements)
        {
            TurnstileIn(false, elements);
        }

        static void TurnstileBack(params FrameworkElement[] elements)
        {
            TurnstileIn(true, elements);
        }

        static void TurnstileIn(bool back, FrameworkElement[] elements)
        {
            var sb = new Storyboard();
            foreach (var el in elements)
            {
                var p = new PlaneProjection { CenterOfRotationX = 0, RotationY = back ? 50 : -80 };
                el.Projection = p;
                var a = new DoubleAnimation
                {
                    From = back ? 50 : -80,
                    To = 0,
                    Duration = TimeSpan.FromMilliseconds(350),
                    EasingFunction = new ExponentialEase { Exponent = 6, EasingMode = EasingMode.EaseOut },
                };
                Storyboard.SetTarget(a, p);
                Storyboard.SetTargetProperty(a, "RotationY");
                sb.Children.Add(a);
            }
            sb.Completed += (s, e) =>
            {
                // Without a projection the element is drawn as before (no 3D layer kept around)
                foreach (var el in elements)
                    el.Projection = null;
            };
            sb.Begin();
        }

        // Menu items (the "..." menus): they drop to half opacity while pressed, as the phone's
        // menus do; no color change
        void HookMenuFeedback()
        {
            foreach (var panel in new Panel[] { MenuPanel, TabsMenu })
            {
                foreach (var child in panel.Children)
                {
                    var item = child as UIElement;
                    if (item == null)
                        continue;
                    item.PointerPressed += MenuItem_Pressed;
                    item.PointerReleased += MenuItem_Released;
                    item.PointerExited += MenuItem_Released;
                    item.PointerCaptureLost += MenuItem_Released;
                }
            }
        }

        // Items dimmed because they don't apply to the page (OpenMenu) keep their opacity
        static readonly object Pressed = new object();

        static void MenuItem_Pressed(object sender, PointerRoutedEventArgs e)
        {
            var el = sender as FrameworkElement;
            if (el != null && el.Opacity == 1)
            {
                el.Opacity = 0.5;
                el.Tag = Pressed;
            }
        }

        static void MenuItem_Released(object sender, PointerRoutedEventArgs e)
        {
            var el = sender as FrameworkElement;
            if (el != null && el.Tag == Pressed)
            {
                el.Opacity = 1;
                el.Tag = null;
            }
        }
    }
}
