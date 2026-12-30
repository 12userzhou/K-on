package org.qingyin.player;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.webkit.CookieManager;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebSettings;
import android.webkit.WebStorage;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.util.Arrays;
import java.util.HashSet;
import java.util.Set;

// Private activity. No exported callbacks, shared browser profile, JS bridge,
// password fields in the player, arbitrary intent URLs or external results.
public final class PlatformLogin extends Activity {
    private static final Set<String> AUTH = new HashSet<>(Arrays.asList(
        "open.weixin.qq.com", "graph.qq.com", "openmobile.qq.com", "xui.ptlogin2.qq.com",
        "ssl.ptlogin2.qq.com", "ui.ptlogin2.qq.com", "ptlogin2.qq.com", "connect.qq.com",
        "passport.weibo.com", "api.weibo.com", "passport.weibo.cn", "open.work.weixin.qq.com"));
    private static String current, result, site, panel;
    private static PlatformLogin active;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private String attempt, origin, host;
    private WebView web;
    private TextView label;
    private boolean finished, opened, siteOnly;

    // Independent website windows have no result channel and cannot approve.
    public static synchronized boolean launchSite(Context context, String url, String script) {
        if (!"https://www.kuwo.cn/".equals(url) && !"https://www.kugou.com/".equals(url)
                && !"https://music.migu.cn/v5/".equals(url)) return false;
        return launch(context, "site", url, script);
    }
    private Set<String> keys;

    // Package-scoped launcher intents also work when an app has no HTTPS
    // intent filter. Never attach a pending approval to the launcher intent.
    public static boolean launchClient(Context context, String pkg) {
        if (!(context instanceof Activity)) return false;
        try {
            Intent launch = context.getPackageManager().getLaunchIntentForPackage(pkg);
            if (launch == null) return false;
            launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED);
            context.startActivity(launch);
            return true;
        } catch (RuntimeException unavailable) {
            return false;
        }
    }

    // Called only with a package and an origin checked in AppConfirmation.
    public static boolean confirmInApp(Context context, String pkg, String url) {
        if (!(context instanceof Activity)) return false;
        try {
            Intent request = new Intent(Intent.ACTION_VIEW, Uri.parse(url)).setPackage(pkg);
            request.addCategory(Intent.CATEGORY_BROWSABLE);
            context.startActivity(request);
            return true;
        } catch (RuntimeException unavailable) {
            return false;
        }
    }

    // The Qt worker polls a single in-memory response, tied to a random attempt.
    public static synchronized boolean launch(Context context, String id, String url, String script) {
        if (!(context instanceof Activity) || current != null || active != null) return false;
        current = id;
        site = url;
        panel = script;
        result = null;
        try {
            context.startActivity(new Intent(context, PlatformLogin.class).putExtra("attempt", id));
            return true;
        } catch (RuntimeException unavailable) {
            current = site = panel = null;
            return false;
        }
    }
    public static synchronized String receive(String id, boolean cancel) {
        if (!id.equals(current)) return "cancelled";
        if (!cancel && result == null) return "";
        String value = cancel ? "cancelled" : result;
        current = result = site = panel = null;
        PlatformLogin owner = active;
        if (cancel && owner != null) owner.runOnUiThread(() -> owner.complete("cancelled"));
        return value;
    }

    private boolean allowed(Uri uri) {
        if (uri == null || !"https".equals(uri.getScheme()) || uri.getUserInfo() != null ||
            (uri.getPort() != -1 && uri.getPort() != 443)) return false;
        String h = uri.getHost();
        return h != null && (h.equals(host) || h.endsWith("." + host) || AUTH.contains(h));
    }

    private void openAuthorizedApp(WebResourceRequest request) {
        Uri uri = request.getUrl();
        String currentUrl = web.getUrl();
        if (currentUrl == null || !allowed(Uri.parse(currentUrl))) return;
        final boolean qq = "mqqapi".equals(uri.getScheme()) && "openmobile".equals(uri.getHost()) &&
                           "/login".equals(uri.getPath());
        final boolean wechat = "weixin".equals(uri.getScheme()) && "dl".equals(uri.getHost()) &&
                               ("/business".equals(uri.getPath()) || "/auth".equals(uri.getPath()));
        if (!(qq || wechat) || !request.isForMainFrame() || uri.getUserInfo() != null ||
             uri.getFragment() != null || uri.toString().length() > 8192) {
            label.setText("此跳转不可用，请选择官网提供的其他登录方式。");
            return;
        }
        String name = qq ? "QQ" : "微信";
        new AlertDialog.Builder(this).setTitle("打开" + name + "？")
            .setMessage("官网请求在本机应用中确认。请核对授权页面中的应用和账号。")
            .setNegativeButton("取消", null)
            .setPositiveButton("打开", (d, n) -> {
                if (!finished && !confirmInApp(this, qq ? "com.tencent.mobileqq" : "com.tencent.mm", uri.toString()))
                    label.setText("无法打开" + name + "，可在官网选择其他登录方式。");
            }).show();
    }

    private void complete(String response) {
        if (finished) return;
        finished = true;
        synchronized (PlatformLogin.class) {
            if (attempt != null && attempt.equals(current) && result == null) {
                if (siteOnly) current = site = panel = null;
                else result = response;
            }
            if (active == this) active = null;
        }
        handler.removeCallbacksAndMessages(null);
        if (web != null) {
            web.stopLoading();
            web.clearHistory();
            web.clearCache(true);
            web.clearFormData();
            if (web.getParent() instanceof ViewGroup) ((ViewGroup) web.getParent()).removeView(web);
            web.destroy();
            web = null;
            CookieManager.getInstance().removeAllCookies(null);
            WebStorage.getInstance().deleteAllData();
        }
        finish();
    }

    // Only after a separate, explicit user confirmation. Read the first-party
    // origin of this login window, never a QQ/WeChat authorization page.
    private void approve() {
        if (finished || siteOnly || web == null) return;
        String cookies = CookieManager.getInstance().getCookie(origin);
        StringBuilder selected = new StringBuilder();
        if (cookies != null) for (String pair : cookies.split(";")) {
            pair = pair.trim();
            int split = pair.indexOf('=');
            if (split < 1 || !keys.contains(pair.substring(0, split)) || pair.length() > 8224) continue;
            if (selected.length() != 0) selected.append("; ");
            selected.append(pair);
        }
        if (selected.length() == 0 || selected.length() > 32768) {
            label.setText("还没有检测到平台登录，请在官网完成登录后重试。");
            return;
        }
        complete("ok:" + selected.toString());
    }

    private Button button(LinearLayout bar, String title, View.OnClickListener listener) {
        Button b = new Button(this);
        b.setText(title);
        b.setTextSize(14);
        b.setPadding(4, 0, 4, 0);
        b.setOnClickListener(listener);
        bar.addView(b, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        return b;
    }

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        attempt = getIntent().getStringExtra("attempt");
        synchronized (PlatformLogin.class) {
            if (attempt == null || !attempt.equals(current) || active != null) { finished = true; finish(); return; }
            active = this;
            siteOnly = "site".equals(attempt);
            origin = site;
        }
        switch (origin) {
        case "https://www.kuwo.cn/":
        case "https://www.kugou.com/":
            if (!siteOnly) { complete("web-failed"); return; }
            host = origin.contains("kuwo.cn") ? "kuwo.cn" : "kugou.com";
            break;
        case "https://passport.bilibili.com/login":
            host = "bilibili.com";
            keys = new HashSet<>(Arrays.asList("SESSDATA","DedeUserID","DedeUserID__ckMd5","bili_jct","sid"));
            break;
        case "https://music.163.com/":
            host = "music.163.com";
            keys = new HashSet<>(Arrays.asList("MUSIC_U","__csrf"));
            break;
        case "https://y.qq.com/":
            host = "y.qq.com";
            keys = new HashSet<>(Arrays.asList("uin","qqmusic_uin","qqmusic_key","qm_keyst","wxuin",
                "wxunionid","login_type","tmeLoginType","musicid"));
            break;
        case "https://music.migu.cn/v5/":
            host = "migu.cn";
            keys = new HashSet<>(Arrays.asList("pacmtoken","pacmToken"));
            break;
        default: complete("web-failed"); return;
        }
        try {
            buildView();
        } catch (RuntimeException unavailable) {
            complete("web-failed");
        }
    }

    private void buildView() {
        LinearLayout frame = new LinearLayout(this);
        frame.setOrientation(LinearLayout.VERTICAL);
        frame.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
        frame.setPadding(12,12,12,0);
        if (android.os.Build.VERSION.SDK_INT >= 35) {
            frame.setOnApplyWindowInsetsListener((v, insets) -> {
                android.graphics.Insets safe = insets.getInsets(WindowInsets.Type.systemBars()
                        | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
                v.setPadding(safe.left + 12, safe.top + 12, safe.right + 12, safe.bottom);
                return WindowInsets.CONSUMED;
            });
        }
        LinearLayout bar = new LinearLayout(this);
        frame.addView(bar);
        button(bar, "重试", v -> { opened = false; web.loadUrl(origin); });
        if (!siteOnly) button(bar, "授权轻音", v -> approve()).setTextColor(Color.rgb(5, 113, 90));
        button(bar, siteOnly ? "关闭官网" : "取消", v -> complete("cancelled"));
        label = new TextView(this);
        label.setTextSize(13);
        label.setText(siteOnly ? "本次登录仅在官网生效，关闭后清除。" : "请在官网登录。点「授权轻音」才会把本次登录用于轻音。");
        frame.addView(label);
        web = new WebView(this);
        frame.addView(web, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        setContentView(frame);
        WebView.setWebContentsDebuggingEnabled(false);
        WebSettings settings = web.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        settings.setDomStorageEnabled(true);
        settings.setMixedContentMode(WebSettings.MIXED_CONTENT_NEVER_ALLOW);
        settings.setCacheMode(WebSettings.LOAD_NO_CACHE);
        settings.setGeolocationEnabled(false);
        settings.setSupportZoom(true);
        settings.setBuiltInZoomControls(true);
        settings.setDisplayZoomControls(false);
        settings.setUseWideViewPort(true);
        settings.setLoadWithOverviewMode(true);
        settings.setJavaScriptCanOpenWindowsAutomatically(false);
        settings.setSupportMultipleWindows(false);
        web.setWebChromeClient(new WebChromeClient() {
            @Override public boolean onConsoleMessage(android.webkit.ConsoleMessage message) { return true; }
        });
        web.setWebViewClient(new WebViewClient() {
            @Override public boolean onRenderProcessGone(WebView view, android.webkit.RenderProcessGoneDetail detail) {
                if (view == web) {
                    web = null;
                    if (view.getParent() instanceof ViewGroup) ((ViewGroup) view.getParent()).removeView(view);
                    view.destroy();
                    CookieManager.getInstance().removeAllCookies(null);
                    WebStorage.getInstance().deleteAllData();
                    complete("web-failed");
                }
                return true;
            }
            @Override public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                Uri uri = request.getUrl();
                if ("https".equals(uri.getScheme()))
                    return request.isForMainFrame() && !allowed(uri);
                if (request.isForMainFrame()) openAuthorizedApp(request);
                return true;
            }
            @Override public void onPageStarted(WebView view, String url, Bitmap icon) {
                if (finished) return;
                Uri uri = Uri.parse(url);
                if (!allowed(uri)) {
                    view.stopLoading();
                    label.setText("已拦截非登录页面，可返回官网重试。");
                    return;
                }
                label.setText(uri.getHost() + (siteOnly ? "  ·  仅在官网生效" : "  ·  仅当你点「授权轻音」时才同步本次登录。"));
            }
            @Override public void onPageFinished(WebView view, String url) {
                if (finished || opened || !origin.equals(url) || !origin.equals(view.getUrl())) return;
                opened = true;
                synchronized (PlatformLogin.class) {
                    if (attempt.equals(current) && panel != null && !panel.isEmpty())
                        view.evaluateJavascript(panel, null);
                }
            }
            @Override public void onReceivedError(WebView view, WebResourceRequest req, WebResourceError err) {
                if (req.isForMainFrame()) label.setText("官网加载失败，请重试或切换登录方式。");
            }
        });
        CookieManager jar = CookieManager.getInstance();
        jar.setAcceptThirdPartyCookies(web, false);
        WebStorage.getInstance().deleteAllData();
        jar.removeAllCookies(done -> { if (!finished) web.loadUrl(origin); });
        if (!siteOnly) handler.postDelayed(() -> complete("web-expired"), 300000);
    }
    @Override public void onBackPressed() {
        if (web != null && web.canGoBack()) web.goBack();
        else complete("cancelled");
    }
    @Override protected void onDestroy() {
        complete("cancelled");
        super.onDestroy();
    }
}
