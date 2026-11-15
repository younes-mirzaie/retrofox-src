using System;
using Windows.ApplicationModel.Activation;
using Windows.UI.Xaml;
using Windows.UI.Xaml.Controls;

namespace Retrofox
{
    public sealed partial class App : Application
    {
        public App()
        {
            this.InitializeComponent();
        }

        protected override void OnLaunched(LaunchActivatedEventArgs e)
        {
            var frame = EnsureFrame();
            if (frame.Content == null)
            {
                frame.Navigate(typeof(MainPage), e.Arguments);
            }
            else if (!string.IsNullOrEmpty(e.Arguments))
            {
                // Already running: a pinned page's tile opens its page
                var page = frame.Content as MainPage;
                if (page != null)
                    page.OpenFromTile(e.Arguments);
            }
            Window.Current.Activate();
        }

        // retrofox:<address> from another app (Launcher.LaunchUriAsync), e.g. Retrobird's
        // "retrofox:https://login.microsoftonline.com/...": the address opens in a new tab, on a cold
        // start or while running. Only http and https addresses; anything else is ignored.
        protected override void OnActivated(IActivatedEventArgs args)
        {
            var frame = EnsureFrame();
            if (frame.Content == null)
                frame.Navigate(typeof(MainPage), null);
            var protocol = args as ProtocolActivatedEventArgs;
            if (protocol != null && protocol.Uri != null)
            {
                string s = protocol.Uri.OriginalString;
                const string scheme = "retrofox:";
                if (s.StartsWith(scheme, StringComparison.OrdinalIgnoreCase))
                    s = s.Substring(scheme.Length);
                if (s.StartsWith("http://", StringComparison.OrdinalIgnoreCase) ||
                    s.StartsWith("https://", StringComparison.OrdinalIgnoreCase))
                {
                    var page = frame.Content as MainPage;
                    if (page != null)
                        page.OpenInNewTab(s);
                }
            }
            Window.Current.Activate();
        }

        static Frame EnsureFrame()
        {
            var frame = Window.Current.Content as Frame;
            if (frame == null)
            {
                frame = new Frame();
                Window.Current.Content = frame;
            }
            return frame;
        }
    }
}
