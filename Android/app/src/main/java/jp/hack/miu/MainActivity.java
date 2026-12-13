package jp.hack.miu;
import android.app.AlertDialog;
import android.app.NativeActivity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.UriPermission;
import android.content.res.Configuration;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.system.Os;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.ScaleGestureDetector;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.webkit.JavascriptInterface;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.PopupWindow;
import android.widget.TextView;
import android.widget.Toast;
import androidx.appcompat.widget.AppCompatEditText;
import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.channels.FileChannel;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.UUID;
import java.util.concurrent.atomic.AtomicLong;

public class MainActivity extends NativeActivity {
    public native String[] cmdPaletteCatalog();
    public native int cmdPaletteAvailability(boolean hasDocOnDisk);
    public native String[] cmdPaletteExtractSymbols();
    public native String[] cmdPaletteSearch(String query, String[] labels, int[] recent, int available, String[] symbols, boolean japanese);
    public native String cmdGetStandaloneExportHtml(boolean isDark);
    public native String cmdExecutePaletteNative(int id, int auxArg, boolean japanese);
    public native boolean cmdExecuteCommandById(int id);
    CommandPaletteOverlay commandPaletteOverlay;
    private PopupWindow commandPalettePopup;
    private final int[] paletteRecent = new int[10];
    private int themeModeOverride = 0; // 0 = System, 1 = Light, 2 = Dark
    private static final int REQUEST_CODE_EXPORT_PREVIEW_HTML = 1003;
    private byte[] pendingExportHtmlBytes = null;

    boolean hasOpenDocumentOnDisk() {
        return currentDocumentUri != null;
    }

    private void showCommandPalette() {
        showCommandPalette(null);
    }

    private void showCommandPalette(String initialQuery) {
        if(commandPaletteOverlay!=null) {
            if(initialQuery!=null && !initialQuery.isEmpty()) {
                commandPaletteOverlay.enterSubMode(initialQuery);
                return;
            }
            closeCommandPalette();
            return;
        }
        closeHelpUI(); dismissCategoryPopup();
        if(searchToolbar!=null && searchToolbar.getVisibility()==View.VISIBLE) resetToolbarToMainInternal();
        mainHandler.removeCallbacks(hideToolbarRunnable);
        isToolbarRequestedByTap=false;
        isKeyboardOpen=false;
        if(toolbarPopup!=null) toolbarPopup.dismiss();
        finishComposingTextNative();
        commandPaletteOverlay=new CommandPaletteOverlay(this,sysGutterBgColor,sysTextColor,sysAccentColor,paletteRecent,initialQuery);
        // NativeActivity owns the window surface for Vulkan; ordinary content
        // views cannot composite over it. Use an attached native panel, as the
        // existing floating toolbar does, without a Dialog, Activity or WebView.
        commandPalettePopup=new PopupWindow(commandPaletteOverlay,ViewGroup.LayoutParams.MATCH_PARENT,ViewGroup.LayoutParams.MATCH_PARENT,true);
        commandPalettePopup.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        commandPalettePopup.setInputMethodMode(PopupWindow.INPUT_METHOD_NEEDED);
        commandPalettePopup.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        commandPalettePopup.setOnDismissListener(() -> {
            commandPalettePopup=null;
            commandPaletteOverlay=null;
            if(imeView!=null) imeView.requestFocus();
        });
        commandPalettePopup.showAtLocation(rootView,Gravity.TOP|Gravity.LEFT,0,0);
    }
    void closeCommandPalette() {
        if(commandPalettePopup!=null) commandPalettePopup.dismiss();
    }
    private void applyThemeModeOverrideUI(int mode) {
        themeModeOverride = mode;
        boolean isDark = isDarkThemeActive();
        updateSystemColors();
        updateSystemUI(isDark);
        if (overlayTitleView != null) overlayTitleView.setTextColor(sysAccentColor);
        dismissCategoryPopup();
        if (toolbarPopup != null && toolbarPopup.getContentView() != null) {
            View root = toolbarPopup.getContentView();
            updateViewColors(root);
            updateToolbarToggleStates();
        }
        if (isLivePreviewVisible) {
            previewShellLoaded = false;
            updateLivePreviewContent(true);
            updatePreviewLayout();
        }
    }
    private void actionExportPreviewHtml() {
        String html = cmdGetStandaloneExportHtml(isDarkThemeActive());
        if (html == null) html = "";
        pendingExportHtmlBytes = html.getBytes(java.nio.charset.StandardCharsets.UTF_8);
        String baseName = (currentDocumentUri != null) ? getFileName(currentDocumentUri) : "Preview";
        int dot = baseName.lastIndexOf('.');
        if (dot > 0) baseName = baseName.substring(0, dot);
        Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("text/html");
        intent.putExtra(Intent.EXTRA_TITLE, baseName + ".html");
        startActivityForResult(intent, REQUEST_CODE_EXPORT_PREVIEW_HTML);
    }
    void executePaletteCommand(int id,int aux) {
        final boolean ja = "ja".equals(Locale.getDefault().getLanguage());
        boolean handled = true;
        switch(id) {
        case 1: actionNewDocument(); break;
        case 2: actionOpenDocument(); break;
        case 3: actionSaveDocument(null); break;
        case 4: actionSaveAsDocument(null); break;
        case 5: cmdUndo(); break;
        case 6: cmdRedo(); break;
        case 7: actionCut(); break;
        case 8: actionCopy(); break;
        case 9: actionPaste(); break;
        case 10: cmdSelectAll(); break;
        case 11: openSearchUI(false); break;
        case 12: openSearchUI(true); break;
        case 13: if(aux>0) cmdGoToLine(aux); else actionGoTo(); break;
        case 14: actionToggleWordWrap(); break;
        case 15: toggleLivePreview(); break;
        case 16: cmdToggleComment(); break;
        case 17: cmdConvertCase(true); break;
        case 18: cmdConvertCase(false); break;
        case 21: cmdZoom(1); break;
        case 22: cmdZoom(-1); break;
        case 23: cmdZoom(0); break;
        case 24: showHelpUI(); break;
        case 47: // ReloadFromDisk
            if (currentDocumentUri != null) {
                confirmSaveIfNeeded(() -> loadDocumentFromUri(currentDocumentUri));
            } else {
                handled = false;
            }
            break;
        case 48: // ClearRecentFiles
            clearRecentUris();
            Toast.makeText(this, ja ? "履歴を消去しました" : "Cleared Recent Files", Toast.LENGTH_SHORT).show();
            break;
        case 91: { // CopyFilePath
            String pathStr = (currentDocumentUri != null) ? getFileName(currentDocumentUri) : getStringResourceByName("untitled");
            if (currentDocumentUri != null && "file".equals(currentDocumentUri.getScheme()) && currentDocumentUri.getPath() != null) {
                pathStr = currentDocumentUri.getPath();
            } else if (currentDocumentUri != null) {
                pathStr = currentDocumentUri.toString();
            }
            android.content.ClipboardManager cb = (android.content.ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
            if (cb != null) cb.setPrimaryClip(android.content.ClipData.newPlainText("miu_path", pathStr));
            Toast.makeText(this, ja ? "パスをコピーしました" : "Copied Path", Toast.LENGTH_SHORT).show();
            break;
        }
        case 95: // ExportPreviewHtml
            actionExportPreviewHtml();
            break;
        default: {
            String nativeRes = cmdExecutePaletteNative(id, aux, ja);
            if (nativeRes == null) {
                if (id == 42 || id == 43) {
                    openSearchUI(false);
                } else {
                    handled = false;
                }
            } else if (nativeRes.startsWith("TOAST:")) {
                Toast.makeText(this, nativeRes.substring(6), Toast.LENGTH_SHORT).show();
            } else if (nativeRes.startsWith("CLIP:")) {
                String rest = nativeRes.substring(5);
                int nl = rest.indexOf('\n');
                String toastMsg = nl >= 0 ? rest.substring(0, nl) : (ja ? "コピーしました" : "Copied");
                String clipPayload = nl >= 0 ? rest.substring(nl + 1) : rest;
                android.content.ClipboardManager cb = (android.content.ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
                if (cb != null) cb.setPrimaryClip(android.content.ClipData.newPlainText("miu_svg", clipPayload));
                Toast.makeText(this, toastMsg, Toast.LENGTH_SHORT).show();
            } else if (nativeRes.startsWith("THEME:") && nativeRes.length() >= 8) {
                int mode = nativeRes.charAt(6) - '0';
                String toastMsg = nativeRes.substring(8);
                applyThemeModeOverrideUI(mode);
                Toast.makeText(this, toastMsg, Toast.LENGTH_SHORT).show();
            }
            if (handled && isLivePreviewVisible) {
                if (id == 67) previewShellLoaded = false;
                updateLivePreviewContent(id == 67);
            }
            break;
        }
        }
        if (!handled) return;
        int pos=paletteRecent.length-1;
        for(int i=0;i<paletteRecent.length;i++) if(paletteRecent[i]==id) { pos=i; break; }
        for(int i=pos;i>0;i--) paletteRecent[i]=paletteRecent[i-1];
        paletteRecent[0]=id;
    }
    static { System.loadLibrary("miu"); }
    private int sysBgColor, sysTextColor, sysGutterBgColor, sysGutterTextColor, sysAccentColor;
    private TextView overlayTitleView;
    public native void commitText(String text);
    public native void setComposingText(String text);
    public native void deleteSurroundingText();
    public native void deleteSurroundingTextUtf16(int beforeLength, int afterLength);
    public native void updateVisibleHeight(int bottomInset);
    public native void updateTopMargin(int topMargin);
    public native void updateHorizontalMargins(int leftInset, int rightInset);
    public native void cmdNewDocument();
    public native boolean cmdOpenDocument(String filePath);
    public native String cmdGetCharset();
    public native boolean cmdIsDirty();
    public native String cmdGetTextContent();
    public native void cmdMarkSaved();
    public native void cmdSetSearchOptions(String query, String replace, boolean matchCase, boolean wholeWord, boolean regex);
    public native void cmdFindNext(boolean forward);
    public native void cmdReplaceNext();
    public native int cmdReplaceAll();
    public native void finishComposingTextNative();
    public native void cmdSetDisplayFileName(String name);
    public native void cmdTop();
    public native void cmdBottom();
    public native void cmdGoToLine(int line);
    public native void cmdUndo();
    public native void cmdRedo();
    public native void cmdSelectAll();
    public native String cmdCut();
    public native void cmdDeleteForCut();
    public native String cmdCopy();
    public native void cmdPaste(String text);
    public native int cmdGetCurrentLine();
    public native byte[] cmdGetSaveData();
    public native String cmdGetAutoSearchText();
    public native void cmdMoveCursor(int direction, boolean isCtrl, boolean keepAnchor);
    public native void deleteForwardText();
    public native void cmdMoveHomeEnd(boolean isHome, boolean isCtrl, boolean keepAnchor);
    public native void cmdSelectNextOccurrence();
    public native void cmdClearSelectionAndMultiCursor();
    public native void cmdPageMove(boolean isUp, boolean keepAnchor);
    public native void cmdIndentLines(boolean isUnindent);
    public native void cmdZoom(int mode);
    public native void cmdToggleComment();
    public native boolean cmdToggleWordWrap();
    public native boolean cmdIsWordWrapEnabled();
    public native void cmdSetWordWrapEnabled(boolean enabled);
    public native void cmdDeleteLine();
    public native void cmdMoveLines(boolean up);
    public native void cmdDuplicateLines(boolean up);
    public native void cmdJumpToBracket(boolean select);
    public native void cmdConvertCase(boolean toUpper);
    public native void cmdAddCursor(boolean up);
    public native void cmdMoveRectSelection(int dLine, int dCol);
    public native void cmdSetEditorViewportSize(int widthPx, int heightPx);
    public native void cmdSetHelpVisible(boolean visible);
    public native String cmdGetPreviewHtml(boolean isDark);
    public native boolean cmdIsLastPreviewMdOrMermaid();
    public native String cmdGetPreviewDomUpdateJs(boolean isDark);
    public native void cmdHandlePreviewMessage(String msg);
    public native double[] cmdGetViewState();
    public native void cmdSetViewState(float scrollX, float scrollY, long head, long anchor, boolean wordWrap);
    public native boolean cmdSaveInstanceDraft(String draftPath);
    public native boolean cmdRestoreInstanceDraft(String draftPath);
    public native String cmdGetTextBeforeCursor(int length);
    public native String cmdGetTextAfterCursor(int length);
    public native String cmdGetSelectedText();
    public native boolean cmdWasLastSaveEncodingError();
    public native void cmdSetEncodingUtf8();

    private static MainActivity sActiveInstance = null;
    private static String sInternalClipboardFallback = null;
    private static boolean sInternalClipboardOversize = false;
    private static long sInternalClipboardTimestamp = 0L;
    private static final String INSTANCE_DRAFT_FILE = "instance_state_draft.bin";
    private static final String STATE_HAS_DRAFT = "state_has_draft";
    private static final String STATE_DOC_URI = "state_doc_uri";
    private static final String STATE_LAST_MOD = "state_last_mod";
    private static final String STATE_TEMP_OPEN_PATH = "state_temp_open_path";
    private static final String STATE_PREVIEW_VISIBLE = "state_preview_visible";
    private static final String STATE_PREVIEW_RATIO = "state_preview_ratio";
    private static final String STATE_SEARCH_QUERY = "state_search_query";
    private static final String STATE_REPLACE_QUERY = "state_replace_query";
    private static final String STATE_MATCH_CASE = "state_match_case";
    private static final String STATE_WHOLE_WORD = "state_whole_word";
    private static final String STATE_REGEX = "state_regex";

    private ImeBridgeView imeView;
    private PopupWindow toolbarPopup;
    private AlertDialog activeAlertDialog = null;
    private PopupWindow categoryPopup;
    private int activeCategoryIndex = -1;
    private View activeCategoryButton = null;
    private PopupWindow titleOverlayPopup;
    private PopupWindow helpPopup;
    private View rootView;
    private boolean isKeyboardOpen = false;
    private boolean isToolbarRequestedByTap = false;
    private boolean lastImeInsetVisible = false;
    private int lastSystemBarsBottomInset = 0;
    private int lastKeyboardHeight = 0;
    private int currentEffectiveBottomInset = 0;
    private int currentCppTopMargin = 0;
    private int currentLeftInset = 0;
    private int currentRightInset = 0;
    private boolean isSwitchingUI = false;
    private FrameLayout mainToolbar;
    private LinearLayout searchContainer;
    private LinearLayout searchToolbar;
    private LinearLayout replaceToolbar;
    private SearchEditText searchField;
    private SearchEditText replaceField;
    private TextView previewToolbarBtn;
    private TextView wordWrapToolbarBtn;
    private boolean searchMatchCase = false;
    private boolean searchWholeWord = false;
    private boolean searchRegex = false;
    private static final int REQUEST_CODE_OPEN_DOCUMENT = 1001;
    private static final int REQUEST_CODE_SAVE_DOCUMENT = 1002;
    private static final String PREFS_NAME = "miu_prefs";
    private static final String KEY_RECENT_URIS = "recent_uris";
    private static final int MAX_RECENT_FILES = 10;
    private static final long MAX_OPEN_STREAM_BYTES = 256L * 1024L * 1024L;
    private Uri currentDocumentUri = null;
    private long lastKnownModifiedTime = 0L;
    private boolean isShowingReloadPrompt = false;
    private volatile boolean isOpeningDocument = false;
    private final AtomicLong openTaskGeneration = new AtomicLong(0L);
    private AlertDialog activeLoadingDialog = null;
    private final Set<String> sessionPersistedUris = Collections.synchronizedSet(new HashSet<>());
    private Runnable pendingAction = null;
    private File activeTempOpenFile = null;

    // Live Preview state
    private PopupWindow previewPopup;
    private FrameLayout previewOverlayContainer;
    private PreviewWebView previewWebView;
    private SplitterView splitterView;
    private boolean isLivePreviewVisible = false;
    private boolean previewShellLoaded = false;
    private boolean pendingPreviewShellIsMdOrMermaid = false;
    private boolean pendingPreviewDomRefresh = false;
    private float previewSplitRatio = 0.5f;

    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private final Runnable hideToolbarRunnable = new Runnable() {
        @Override public void run() {
            dismissCategoryPopup();
            if (toolbarPopup != null && toolbarPopup.isShowing()) {
                toolbarPopup.dismiss();
                resetToolbarToMainInternal();
            }
            isKeyboardOpen = false;
            lastKeyboardHeight = lastSystemBarsBottomInset;
            currentEffectiveBottomInset = lastSystemBarsBottomInset;
            updatePreviewLayout();
        }
    };
    private final Runnable debouncedPreviewUpdateRunnable = new Runnable() {
        @Override public void run() {
            if (isLivePreviewVisible) {
                updateLivePreviewContent(false);
            }
        }
    };

    public String getStringResourceByName(String resName) {
        int resId = getResources().getIdentifier(resName, "string", getPackageName());
        if (resId != 0) return getString(resId);
        return resName;
    }

    private boolean isDarkThemeActive() {
        if (themeModeOverride == 1) return false;
        if (themeModeOverride == 2) return true;
        int uiMode = getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK;
        return uiMode == Configuration.UI_MODE_NIGHT_YES;
    }

    private void updateSystemUI(boolean isDark) {
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_DRAWS_SYSTEM_BAR_BACKGROUNDS);
        getWindow().setStatusBarColor(Color.TRANSPARENT);
        getWindow().setNavigationBarColor(sysGutterBgColor);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            getWindow().setDecorFitsSystemWindows(false);
            android.view.WindowInsetsController controller = getWindow().getInsetsController();
            if (controller != null) {
                int appearance = 0;
                if (!isDark) {
                    appearance = android.view.WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS | android.view.WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
                }
                controller.setSystemBarsAppearance(appearance, android.view.WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS | android.view.WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS);
            }
        } else {
            int flags = View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_STABLE;
            if (!isDark) {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) flags |= View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) flags |= View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
            }
            getWindow().getDecorView().setSystemUiVisibility(flags);
        }
    }

    @Override protected void onCreate(Bundle savedInstanceState) {
        boolean initIsDark = isDarkThemeActive();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) setTheme(android.R.style.Theme_DeviceDefault_DayNight);
        else setTheme(initIsDark ? android.R.style.Theme_DeviceDefault : android.R.style.Theme_DeviceDefault_Light);
        requestWindowFeature(android.view.Window.FEATURE_NO_TITLE);
        super.onCreate(savedInstanceState);
        sActiveInstance = this;
        updateSystemColors();
        boolean isDark = isDarkThemeActive();
        updateSystemUI(isDark);
        imeView = new ImeBridgeView(this);
        addContentView(imeView, new ViewGroup.LayoutParams(1, 1));
        setupPreviewOverlay();
        FrameLayout uiOverlayContainer = new FrameLayout(this);
        uiOverlayContainer.setClickable(false);
        uiOverlayContainer.setFocusable(false);
        overlayTitleView = new TextView(this);
        overlayTitleView.setTextSize(13.0f);
        overlayTitleView.setSingleLine(true);
        overlayTitleView.setMaxLines(1);
        overlayTitleView.setEllipsize(android.text.TextUtils.TruncateAt.END);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) overlayTitleView.setAutoSizeTextTypeUniformWithConfiguration(4, 13, 1, TypedValue.COMPLEX_UNIT_DIP);
        overlayTitleView.setTextColor(sysAccentColor);
        overlayTitleView.setTypeface(null, android.graphics.Typeface.BOLD);
        overlayTitleView.setGravity(Gravity.CENTER);
        overlayTitleView.setText(getStringResourceByName("untitled"));
        FrameLayout.LayoutParams titleParams = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, (int)(24 * getResources().getDisplayMetrics().density));
        titleParams.gravity = Gravity.TOP;
        uiOverlayContainer.addView(overlayTitleView, titleParams);
        titleOverlayPopup = new PopupWindow(uiOverlayContainer,
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        titleOverlayPopup.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        titleOverlayPopup.setTouchable(false);
        titleOverlayPopup.setFocusable(false);
        titleOverlayPopup.setInputMethodMode(PopupWindow.INPUT_METHOD_NOT_NEEDED);
        titleOverlayPopup.setClippingEnabled(false);
        rootView = getWindow().getDecorView().findViewById(android.R.id.content);
        rootView.post(() -> {
            if (!isFinishing() && !isDestroyed()) {
                Configuration config = getResources().getConfiguration();
                boolean isDeskMode = (config.uiMode & Configuration.UI_MODE_TYPE_MASK) == Configuration.UI_MODE_TYPE_DESK;
                boolean isMultiWindow = false;
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                    isMultiWindow = isInMultiWindowMode();
                }

                if (!isDeskMode && !isMultiWindow) {
                    titleOverlayPopup.showAtLocation(rootView, Gravity.TOP | Gravity.CENTER_HORIZONTAL, 0, 0);
                }

                if (isHardwareKeyboardConnected()) {
                    showHelpUI();
                }
            }
        });
        setupToolbarPopup();
        rootView.setOnApplyWindowInsetsListener((v, insets) -> {
            int bottomInset = 0;
            int topInset = 0;
            int leftInset = 0;
            int rightInset = 0;
            int imeHeight = 0;
            int captionBarHeight = 0;
            boolean imeInsetVisible = false;
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                android.graphics.Insets sysAndCutout = insets.getInsets(
                        WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                imeHeight = insets.getInsets(WindowInsets.Type.ime()).bottom;
                int systemBars = sysAndCutout.bottom;
                lastSystemBarsBottomInset = systemBars;
                bottomInset = Math.max(imeHeight, systemBars);
                topInset = sysAndCutout.top;
                leftInset = sysAndCutout.left;
                rightInset = sysAndCutout.right;
                captionBarHeight = insets.getInsets(WindowInsets.Type.captionBar()).top;
                imeInsetVisible = (imeHeight > 0) || insets.isVisible(WindowInsets.Type.ime());
            } else {
                bottomInset = insets.getSystemWindowInsetBottom();
                topInset = insets.getSystemWindowInsetTop();
                leftInset = insets.getSystemWindowInsetLeft();
                rightInset = insets.getSystemWindowInsetRight();
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P && insets.getDisplayCutout() != null) {
                    topInset = Math.max(topInset, insets.getDisplayCutout().getSafeInsetTop());
                    leftInset = Math.max(leftInset, insets.getDisplayCutout().getSafeInsetLeft());
                    rightInset = Math.max(rightInset, insets.getDisplayCutout().getSafeInsetRight());
                    bottomInset = Math.max(bottomInset, insets.getDisplayCutout().getSafeInsetBottom());
                }
                imeHeight = bottomInset > (rootView.getHeight() * 0.15) ? bottomInset : 0;
                lastSystemBarsBottomInset = (imeHeight > 0) ? 0 : bottomInset;
                imeInsetVisible = (imeHeight > 0);
            }
            if (lastImeInsetVisible && !imeInsetVisible) {
                isToolbarRequestedByTap = false;
            }
            lastImeInsetVisible = imeInsetVisible;
            float density = getResources().getDisplayMetrics().density;
            Configuration config = getResources().getConfiguration();
            boolean isDeskMode = (config.uiMode & Configuration.UI_MODE_TYPE_MASK) == Configuration.UI_MODE_TYPE_DESK;
            boolean isMultiWindow = false;
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                isMultiWindow = isInMultiWindowMode();
            }
            boolean isDesktopOrWindowed = isDeskMode || isMultiWindow || captionBarHeight > 0;
            int titleBarHeightPx = Math.round(24 * density);
            int cppTopMargin;
            if (isDesktopOrWindowed) {
                cppTopMargin = captionBarHeight > 0 ? captionBarHeight : Math.round(48 * density);
            } else {
                cppTopMargin = topInset + titleBarHeightPx + Math.round(4 * density);
            }
            if (overlayTitleView != null) {
                if (isDesktopOrWindowed) {
                    if (titleOverlayPopup != null && titleOverlayPopup.isShowing()) {
                        titleOverlayPopup.dismiss();
                    }
                } else {
                    if (titleOverlayPopup != null && !titleOverlayPopup.isShowing() && !isFinishing() && !isDestroyed()) {
                        titleOverlayPopup.showAtLocation(rootView, Gravity.TOP | Gravity.CENTER_HORIZONTAL, 0, 0);
                    }
                    int relPopupTop = 0;
                    if (titleOverlayPopup != null && titleOverlayPopup.isShowing()) {
                        int[] popLoc = new int[2];
                        int[] rootLoc = new int[2];
                        uiOverlayContainer.getLocationOnScreen(popLoc);
                        rootView.getLocationOnScreen(rootLoc);
                        relPopupTop = Math.max(0, popLoc[1] - rootLoc[1]);
                    }
                    FrameLayout.LayoutParams tp = (FrameLayout.LayoutParams) overlayTitleView.getLayoutParams();
                    tp.topMargin = Math.max(0, topInset - relPopupTop) + Math.round(2 * density);
                    tp.leftMargin = leftInset;
                    tp.rightMargin = rightInset;
                    overlayTitleView.setLayoutParams(tp);
                    if (titleOverlayPopup != null && titleOverlayPopup.isShowing()) {
                        titleOverlayPopup.update(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
                    }
                }
            }
            boolean helpVisible = (helpPopup != null && helpPopup.isShowing());
            boolean currentlyOpen = (imeInsetVisible || isToolbarRequestedByTap) && !helpVisible && commandPaletteOverlay == null;
            if (!helpVisible && commandPaletteOverlay == null && toolbarPopup != null && toolbarPopup.isFocusable() && toolbarPopup.isShowing()) {
                currentlyOpen = true;
                bottomInset = lastKeyboardHeight;
            }
            if (currentlyOpen) {
                lastKeyboardHeight = bottomInset;
                mainHandler.removeCallbacks(hideToolbarRunnable);
                if (!isKeyboardOpen) {
                    showToolbarPopup(bottomInset);
                    isKeyboardOpen = true;
                } else {
                    updateToolbarPopupPosition(bottomInset);
                }
                int toolbarHeight = toolbarPopup != null && toolbarPopup.getContentView() != null && toolbarPopup.getContentView().getHeight() > 0
                        ? toolbarPopup.getContentView().getHeight()
                        : Math.round(48 * density);
                currentEffectiveBottomInset = bottomInset + toolbarHeight;
                updateVisibleHeight(currentEffectiveBottomInset);
            } else if (!isSwitchingUI) {
                if (isKeyboardOpen) {
                    mainHandler.removeCallbacks(hideToolbarRunnable);
                    mainHandler.postDelayed(hideToolbarRunnable, 100);
                }
                int effectiveBottom = helpVisible ? 0 : bottomInset;
                currentEffectiveBottomInset = effectiveBottom;
                updateVisibleHeight(effectiveBottom);
            }
            currentLeftInset = leftInset;
            currentRightInset = rightInset;
            currentCppTopMargin = cppTopMargin;
            updateHorizontalMargins(leftInset, rightInset);
            updateTopMargin(cppTopMargin);
            updatePreviewLayout();
            return insets;
        });
        rootView.addOnLayoutChangeListener((v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> {
            if ((right - left) != (oldRight - oldLeft) || (bottom - top) != (oldBottom - oldTop)) {
                dismissCategoryPopup();
                if (isLivePreviewVisible) {
                    updatePreviewLayout();
                }
            }
        });
        if (savedInstanceState != null) {
            String tempPath = savedInstanceState.getString(STATE_TEMP_OPEN_PATH, null);
            if (tempPath != null && !tempPath.isEmpty()) {
                File tf = new File(tempPath);
                if (tf.exists()) {
                    activeTempOpenFile = tf;
                }
            }
            cleanUnusedOpenTempFiles();
            String uriStr = savedInstanceState.getString(STATE_DOC_URI, null);
            if (uriStr != null && !uriStr.isEmpty()) {
                try {
                    currentDocumentUri = Uri.parse(uriStr);
                } catch (Exception ignored) {
                    currentDocumentUri = null;
                }
            }
            lastKnownModifiedTime = savedInstanceState.getLong(STATE_LAST_MOD, 0L);
            previewSplitRatio = savedInstanceState.getFloat(STATE_PREVIEW_RATIO, 0.5f);
            searchMatchCase = savedInstanceState.getBoolean(STATE_MATCH_CASE, false);
            searchWholeWord = savedInstanceState.getBoolean(STATE_WHOLE_WORD, false);
            searchRegex = savedInstanceState.getBoolean(STATE_REGEX, false);
            String savedSearch = savedInstanceState.getString(STATE_SEARCH_QUERY, "");
            String savedReplace = savedInstanceState.getString(STATE_REPLACE_QUERY, "");
            if (searchField != null && savedSearch != null && !savedSearch.isEmpty()) {
                searchField.setText(savedSearch);
            }
            if (replaceField != null && savedReplace != null && !savedReplace.isEmpty()) {
                replaceField.setText(savedReplace);
            }
            cmdSetSearchOptions(
                    savedSearch != null ? savedSearch : "",
                    savedReplace != null ? savedReplace : "",
                    searchMatchCase,
                    searchWholeWord,
                    searchRegex
            );
            File draftFile = new File(getNoBackupFilesDir(), INSTANCE_DRAFT_FILE);
            boolean restoredDraft = false;
            if (savedInstanceState.getBoolean(STATE_HAS_DRAFT, false) && draftFile.exists()) {
                restoredDraft = cmdRestoreInstanceDraft(draftFile.getAbsolutePath());
            }
            if (!restoredDraft && currentDocumentUri != null) {
                loadDocumentFromUri(currentDocumentUri);
            }
            if (savedInstanceState.getBoolean(STATE_PREVIEW_VISIBLE, false)) {
                isLivePreviewVisible = true;
                mainHandler.post(() -> {
                    if (!isFinishing() && !isDestroyed() && isLivePreviewVisible) {
                        updatePreviewLayout();
                        updateLivePreviewContent(true);
                        updateToolbarToggleStates();
                    }
                });
            }
            updateToolbarToggleStates();
        } else {
            File staleDraft = new File(getNoBackupFilesDir(), INSTANCE_DRAFT_FILE);
            if (staleDraft.exists()) {
                //noinspection ResultOfMethodCallIgnored
                staleDraft.delete();
            }
            File legacyCacheDraft = new File(getCacheDir(), INSTANCE_DRAFT_FILE);
            if (legacyCacheDraft.exists()) {
                //noinspection ResultOfMethodCallIgnored
                legacyCacheDraft.delete();
            }
            cleanUnusedOpenTempFiles();
            Intent intent = getIntent();
            if (intent != null) handleIncomingIntent(intent);
        }
        imeView.postDelayed(this::showSoftwareKeyboardIfNeeded, 300);
    }

    @Override protected void onSaveInstanceState(Bundle outState) {
        try {
            File draftFile = new File(getNoBackupFilesDir(), INSTANCE_DRAFT_FILE);
            boolean hasDraft = cmdSaveInstanceDraft(draftFile.getAbsolutePath());
            if (!hasDraft && draftFile.exists()) {
                //noinspection ResultOfMethodCallIgnored
                draftFile.delete();
            }
            outState.putBoolean(STATE_HAS_DRAFT, hasDraft);
        } catch (Exception ignored) {
            outState.putBoolean(STATE_HAS_DRAFT, false);
        }
        if (currentDocumentUri != null) {
            outState.putString(STATE_DOC_URI, currentDocumentUri.toString());
        }
        outState.putLong(STATE_LAST_MOD, lastKnownModifiedTime);
        if (activeTempOpenFile != null && activeTempOpenFile.exists()) {
            outState.putString(STATE_TEMP_OPEN_PATH, activeTempOpenFile.getAbsolutePath());
        }
        outState.putBoolean(STATE_PREVIEW_VISIBLE, isLivePreviewVisible);
        outState.putFloat(STATE_PREVIEW_RATIO, previewSplitRatio);
        outState.putBoolean(STATE_MATCH_CASE, searchMatchCase);
        outState.putBoolean(STATE_WHOLE_WORD, searchWholeWord);
        outState.putBoolean(STATE_REGEX, searchRegex);
        if (searchField != null && searchField.getText() != null) {
            outState.putString(STATE_SEARCH_QUERY, searchField.getText().toString());
        }
        if (replaceField != null && replaceField.getText() != null) {
            outState.putString(STATE_REPLACE_QUERY, replaceField.getText().toString());
        }
        super.onSaveInstanceState(outState);
    }

    private void cleanUnusedOpenTempFiles() {
        try {
            File cacheOpenDir = new File(getCacheDir(), "open_cache");
            File[] files = cacheOpenDir.listFiles();
            if (files != null) {
                for (File f : files) {
                    if (activeTempOpenFile == null || !f.equals(activeTempOpenFile)) {
                        //noinspection ResultOfMethodCallIgnored
                        f.delete();
                    }
                }
            }
            File legacyFilesOpenDir = new File(getFilesDir(), "open_cache");
            File[] legacyFiles = legacyFilesOpenDir.listFiles();
            if (legacyFiles != null) {
                for (File f : legacyFiles) {
                    if (activeTempOpenFile == null || !f.equals(activeTempOpenFile)) {
                        //noinspection ResultOfMethodCallIgnored
                        f.delete();
                    }
                }
            }
            if (legacyFilesOpenDir.exists()) {
                File[] rem = legacyFilesOpenDir.listFiles();
                if (rem == null || rem.length == 0) {
                    //noinspection ResultOfMethodCallIgnored
                    legacyFilesOpenDir.delete();
                }
            }
            for (int i = 0; i <= 1; i++) {
                File legacy = new File(getCacheDir(), "miu_temp_open_" + i + ".txt");
                if (legacy.exists()) {
                    //noinspection ResultOfMethodCallIgnored
                    legacy.delete();
                }
            }
        } catch (Exception ignored) {}
    }

    @Override protected void onResume() {
        super.onResume();
        checkExternalDocumentModification();
    }

    @Override protected void onPause() {
        saveCurrentViewState();
        super.onPause();
    }

    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        handleIncomingIntent(intent);
    }

    private void handleIncomingIntent(Intent intent) {
        String action = intent.getAction();
        Uri uri = intent.getData();
        if ((Intent.ACTION_VIEW.equals(action) || Intent.ACTION_EDIT.equals(action)) && uri != null) {
            int flags = intent.getFlags();
            if ((flags & Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION) != 0) {
                takePersistablePermissionSafely(uri, flags);
            }
            confirmSaveIfNeeded(() -> loadDocumentFromUri(uri));
        }
    }

    public class MiuPreviewBridge {
        @JavascriptInterface
        public void postMessage(String msg) {
            if (msg != null && msg.startsWith("toggle_task:") && msg.length() <= 256) {
                runOnUiThread(() -> cmdHandlePreviewMessage(msg));
            }
        }
    }

    private int getWindowFullWidth() {
        View decor = getWindow() != null ? getWindow().getDecorView() : null;
        if (decor != null && decor.getWidth() > 0) return decor.getWidth();
        if (rootView != null && rootView.getWidth() > 0) return rootView.getWidth();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            return getWindowManager().getCurrentWindowMetrics().getBounds().width();
        }
        return getResources().getDisplayMetrics().widthPixels;
    }

    private int getWindowFullHeight() {
        View decor = getWindow() != null ? getWindow().getDecorView() : null;
        if (decor != null && decor.getHeight() > 0) return decor.getHeight();
        if (rootView != null && rootView.getHeight() > 0) return rootView.getHeight();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            return getWindowManager().getCurrentWindowMetrics().getBounds().height();
        }
        return getResources().getDisplayMetrics().heightPixels;
    }

    private class SplitterView extends View {
        private final Paint linePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF pillRect = new RectF();
        private boolean isDraggingSplitter = false;
        private boolean isVerticalSplit = false;

        public SplitterView(Context context) {
            super(context);
        }

        public void setVerticalSplit(boolean verticalSplit) {
            if (this.isVerticalSplit != verticalSplit) {
                this.isVerticalSplit = verticalSplit;
                invalidate();
            }
        }

        @Override
        protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            boolean isDark = isDarkThemeActive();
            float density = getResources().getDisplayMetrics().density;
            float cx = getWidth() * 0.5f;
            float cy = getHeight() * 0.5f;

            if (isDraggingSplitter) {
                linePaint.setColor((sysAccentColor & 0x00FFFFFF) | 0x99000000);
                linePaint.setStrokeWidth(Math.max(2f, 1.5f * density));
                pillPaint.setColor((sysAccentColor & 0x00FFFFFF) | 0xCC000000);
            } else {
                linePaint.setColor(isDark ? 0x24FFFFFF : 0x24000000);
                linePaint.setStrokeWidth(Math.max(1f, 1.0f * density));
                pillPaint.setColor(isDark ? 0x45FFFFFF : 0x45000000);
            }

            if (isVerticalSplit) {
                canvas.drawLine(0, cy, getWidth(), cy, linePaint);
                float pillW = 28.0f * density;
                float pillH = 3.5f * density;
                pillRect.set(cx - pillW * 0.5f, cy - pillH * 0.5f, cx + pillW * 0.5f, cy + pillH * 0.5f);
                canvas.drawRoundRect(pillRect, pillH * 0.5f, pillH * 0.5f, pillPaint);
            } else {
                canvas.drawLine(cx, 0, cx, getHeight(), linePaint);
                float pillW = 3.5f * density;
                float pillH = 28.0f * density;
                pillRect.set(cx - pillW * 0.5f, cy - pillH * 0.5f, cx + pillW * 0.5f, cy + pillH * 0.5f);
                canvas.drawRoundRect(pillRect, pillW * 0.5f, pillW * 0.5f, pillPaint);
            }
        }

        @Override
        public boolean onTouchEvent(MotionEvent event) {
            if (!isLivePreviewVisible || previewOverlayContainer == null) return false;
            int action = event.getActionMasked();
            if (action == MotionEvent.ACTION_DOWN) {
                isDraggingSplitter = true;
                invalidate();
                return true;
            } else if (action == MotionEvent.ACTION_MOVE && isDraggingSplitter) {
                int[] winLoc = new int[2];
                if (rootView != null) rootView.getLocationOnScreen(winLoc);
                if (isVerticalSplit) {
                    int totalH = getWindowFullHeight();
                    int topMargin = currentCppTopMargin;
                    if (topMargin <= 0) {
                        int resId = getResources().getIdentifier("status_bar_height", "dimen", "android");
                        topMargin = resId > 0 ? getResources().getDimensionPixelSize(resId) : Math.round(24 * getResources().getDisplayMetrics().density);
                    }
                    int visibleBottom = Math.max(topMargin + 80, totalH - currentEffectiveBottomInset);
                    int availH = visibleBottom - topMargin;
                    if (availH > 0) {
                        float winY = event.getRawY() - winLoc[1];
                        previewSplitRatio = Math.max(0.20f, Math.min(0.80f, (winY - topMargin) / (float) availH));
                        updatePreviewLayout();
                    }
                } else {
                    int usableLeft = currentLeftInset;
                    int usableRight = Math.max(usableLeft + 1, getWindowFullWidth() - currentRightInset);
                    int usableW = usableRight - usableLeft;
                    if (usableW > 0) {
                        float winX = event.getRawX() - winLoc[0];
                        previewSplitRatio = Math.max(0.20f, Math.min(0.80f, (winX - usableLeft) / (float) usableW));
                        updatePreviewLayout();
                    }
                }
                return true;
            } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
                isDraggingSplitter = false;
                invalidate();
                return true;
            }
            return super.onTouchEvent(event);
        }
    }

    private class PreviewWebView extends WebView {
        private final Paint sbPaint = new Paint();
        private final ScaleGestureDetector scaleDetector;
        private float minWebScale = 0.0f;
        private float currentWebScale = 0.0f;
        private float cssZoom = 1.0f;

        public PreviewWebView(Context context) {
            super(context);
            setVerticalScrollBarEnabled(false);
            setHorizontalScrollBarEnabled(false);
            setOverScrollMode(View.OVER_SCROLL_NEVER);
            scaleDetector = new ScaleGestureDetector(context, new ScaleGestureDetector.SimpleOnScaleGestureListener() {
                @Override
                public boolean onScale(ScaleGestureDetector detector) {
                    float factor = detector.getScaleFactor();
                    if (Float.isNaN(factor) || Float.isInfinite(factor) || factor <= 0.0f) return false;
                    float baseScale = minWebScale > 0.0f ? minWebScale : getResources().getDisplayMetrics().density;
                    float curScale = currentWebScale > 0.0f ? currentWebScale : getScale();
                    boolean isNativeZoomedIn = curScale > baseScale * 1.03f;
                    if (!isNativeZoomedIn && (factor < 1.0f || cssZoom < 1.0f)) {
                        float nextZoom = Math.max(0.25f, Math.min(1.0f, cssZoom * factor));
                        if (Math.abs(nextZoom - cssZoom) > 0.002f) {
                            cssZoom = nextZoom;
                            applyCssZoom();
                        }
                        return true;
                    }
                    return false;
                }
            });
        }

        public void onPageLoaded() {
            float sc = getScale();
            if (sc > 0.0f) {
                minWebScale = sc;
                currentWebScale = sc;
            }
            reapplyZoomIfNeeded();
            postInvalidateOnAnimation();
        }

        public void onWebScaleChanged(float oldScale, float newScale) {
            currentWebScale = newScale;
            if (minWebScale <= 0.0f || newScale < minWebScale) {
                minWebScale = newScale;
            }
            postInvalidateOnAnimation();
        }

        public void applyCssZoom() {
            if (Math.abs(cssZoom - 1.0f) < 0.005f) {
                cssZoom = 1.0f;
                evaluateJavascript("if(document.documentElement)document.documentElement.style.zoom='';", null);
            } else {
                String z = String.format(Locale.US, "%.4f", cssZoom);
                evaluateJavascript("if(document.documentElement)document.documentElement.style.zoom='" + z + "';", null);
            }
            postInvalidateOnAnimation();
        }

        public void reapplyZoomIfNeeded() {
            if (cssZoom < 0.995f) {
                applyCssZoom();
            }
        }

        @Override
        public boolean onTouchEvent(MotionEvent ev) {
            boolean wasSubOneZoom = (cssZoom < 0.995f);
            scaleDetector.onTouchEvent(ev);
            boolean isSubOneZoom = (cssZoom < 0.995f);
            if (ev.getPointerCount() >= 2 && (wasSubOneZoom || isSubOneZoom) && ev.getActionMasked() == MotionEvent.ACTION_MOVE) {
                postInvalidateOnAnimation();
                return true;
            }
            boolean handled = super.onTouchEvent(ev);
            postInvalidateOnAnimation();
            return handled;
        }

        @Override
        protected void onScrollChanged(int l, int t, int oldl, int oldt) {
            super.onScrollChanged(l, t, oldl, oldt);
            postInvalidateOnAnimation();
        }

        @Override
        protected void dispatchDraw(Canvas canvas) {
            super.dispatchDraw(canvas);
            int viewW = getWidth();
            int viewH = getHeight();
            if (viewW <= 0 || viewH <= 0) return;

            sbPaint.setColor(isDarkThemeActive() ? 0x40FFFFFF : 0x40000000);
            float sbThickness = 12.0f;
            float minBarLen = 40.0f;
            float margin = 4.0f;
            int sx = getScrollX();
            int sy = getScrollY();

            int vRange = computeVerticalScrollRange();
            int vExtent = computeVerticalScrollExtent();
            int vOffset = computeVerticalScrollOffset();
            if (vRange > vExtent + 1 && vExtent > 0) {
                float displayAreaH = (float) viewH;
                float viewportRatio = Math.min(1.0f, (float) vExtent / (float) vRange);
                float barHeight = Math.min(displayAreaH, Math.max(minBarLen, displayAreaH * viewportRatio));
                float maxScrollY = Math.max(1.0f, (float) (vRange - vExtent));
                float scrollRatio = Math.max(0.0f, Math.min(1.0f, (float) vOffset / maxScrollY));
                float barX = sx + viewW - sbThickness - margin;
                float barY = sy + scrollRatio * (displayAreaH - barHeight);
                canvas.drawRect(barX, barY, barX + sbThickness, barY + barHeight, sbPaint);
            }

            int hRange = computeHorizontalScrollRange();
            int hExtent = computeHorizontalScrollExtent();
            int hOffset = computeHorizontalScrollOffset();
            if (hRange > hExtent + 1 && hExtent > 0) {
                float displayAreaW = (float) viewW;
                float viewportRatio = Math.min(1.0f, (float) hExtent / (float) hRange);
                float barWidth = Math.min(displayAreaW, Math.max(minBarLen, displayAreaW * viewportRatio));
                float maxScrollX = Math.max(1.0f, (float) (hRange - hExtent));
                float scrollRatio = Math.max(0.0f, Math.min(1.0f, (float) hOffset / maxScrollX));
                float barX = sx + scrollRatio * (displayAreaW - barWidth);
                float barY = sy + viewH - sbThickness - margin;
                canvas.drawRect(barX, barY, barX + barWidth, barY + sbThickness, sbPaint);
            }
        }
    }

    private void setupPreviewOverlay() {
        previewOverlayContainer = new FrameLayout(this) {
            @Override
            public boolean dispatchTouchEvent(MotionEvent ev) {
                if (helpPopup != null && helpPopup.isShowing()) {
                    if (ev.getActionMasked() == MotionEvent.ACTION_DOWN) {
                        closeHelpUI();
                    }
                    return true;
                }
                return super.dispatchTouchEvent(ev);
            }
        };
        previewOverlayContainer.setBackgroundColor(Color.TRANSPARENT);

        previewWebView = new PreviewWebView(this);
        WebSettings settings = previewWebView.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(false);
        settings.setDatabaseEnabled(false);
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        settings.setBlockNetworkLoads(true);
        settings.setBlockNetworkImage(true);
        settings.setCacheMode(WebSettings.LOAD_NO_CACHE);
        settings.setSupportZoom(true);
        settings.setBuiltInZoomControls(true);
        settings.setDisplayZoomControls(false);
        previewWebView.setBackgroundColor(isDarkThemeActive() ? Color.BLACK : Color.WHITE);
        previewWebView.addJavascriptInterface(new MiuPreviewBridge(), "miuPreview");
        previewWebView.setWebViewClient(new WebViewClient() {
            private WebResourceResponse blockedOfflineResponse() {
                return new WebResourceResponse("text/plain", "UTF-8", new ByteArrayInputStream(new byte[0]));
            }
            @Override
            public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
                if (request == null || request.getUrl() == null) return blockedOfflineResponse();
                String scheme = request.getUrl().getScheme();
                if (scheme != null && ("data".equalsIgnoreCase(scheme) || "blob".equalsIgnoreCase(scheme))) {
                    return null;
                }
                return blockedOfflineResponse();
            }
            @Override
            public WebResourceResponse shouldInterceptRequest(WebView view, String url) {
                if (url != null && (url.regionMatches(true, 0, "data:", 0, 5) || url.regionMatches(true, 0, "blob:", 0, 5))) {
                    return null;
                }
                return blockedOfflineResponse();
            }
            @Override
            public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                return true;
            }
            @Override
            public boolean shouldOverrideUrlLoading(WebView view, String url) {
                return true;
            }
            @Override
            public void onPageFinished(WebView view, String url) {
                super.onPageFinished(view, url);
                previewShellLoaded = pendingPreviewShellIsMdOrMermaid;
                previewWebView.onPageLoaded();
                if (pendingPreviewDomRefresh && previewShellLoaded && isLivePreviewVisible) {
                    pendingPreviewDomRefresh = false;
                    updateLivePreviewContent(false);
                }
            }
            @Override
            public void onScaleChanged(WebView view, float oldScale, float newScale) {
                super.onScaleChanged(view, oldScale, newScale);
                previewWebView.onWebScaleChanged(oldScale, newScale);
            }
        });

        splitterView = new SplitterView(this);

        previewOverlayContainer.addView(previewWebView);
        previewOverlayContainer.addView(splitterView);

        previewPopup = new PopupWindow(previewOverlayContainer, 100, 100);
        previewPopup.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        previewPopup.setOutsideTouchable(false);
        previewPopup.setFocusable(false);
        previewPopup.setTouchable(true);
        previewPopup.setClippingEnabled(false);
        previewPopup.setInputMethodMode(PopupWindow.INPUT_METHOD_NOT_NEEDED);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            previewPopup.setTouchModal(false);
        }
    }

    private void updatePreviewLayout() {
        if (previewPopup == null || previewOverlayContainer == null || previewWebView == null || splitterView == null) return;
        int totalW = getWindowFullWidth();
        int totalH = getWindowFullHeight();
        if (!isLivePreviewVisible || totalW <= 0 || totalH <= 0) {
            if (previewPopup.isShowing()) {
                previewPopup.dismiss();
            }
            cmdSetEditorViewportSize(0, 0);
            return;
        }
        float density = getResources().getDisplayMetrics().density;
        int topMargin = currentCppTopMargin;
        if (topMargin <= 0) {
            int resId = getResources().getIdentifier("status_bar_height", "dimen", "android");
            topMargin = resId > 0 ? getResources().getDimensionPixelSize(resId) : Math.round(24 * density);
        }
        int visibleBottom = Math.max(topMargin + 80, totalH - currentEffectiveBottomInset);
        int availH = Math.max(1, visibleBottom - topMargin);
        boolean isPortrait = (totalH > totalW);
        splitterView.setVerticalSplit(isPortrait);

        int usableLeft = Math.max(0, currentLeftInset);
        int usableRight = Math.max(usableLeft + 1, totalW - Math.max(0, currentRightInset));
        int usableW = Math.max(1, usableRight - usableLeft);

        int popupX, popupY, popupW, popupH;
        if (isPortrait) {
            int minPaneH = Math.min(availH / 3, Math.round(60 * density));
            int topPaneH = Math.max(minPaneH, Math.min(availH - minPaneH, Math.round(availH * previewSplitRatio)));
            int splitY = topMargin + topPaneH;
            int splitterHitH = Math.round(24 * density);
            int halfSplitter = splitterHitH / 2;

            popupX = usableLeft;
            popupY = Math.max(topMargin, splitY - halfSplitter);
            popupW = usableW;
            popupH = Math.max(1, visibleBottom - popupY);
            int webTop = Math.max(0, splitY - popupY);
            int webH = Math.max(1, visibleBottom - splitY);

            FrameLayout.LayoutParams webParams = new FrameLayout.LayoutParams(usableW, webH);
            webParams.gravity = Gravity.TOP | Gravity.LEFT;
            webParams.leftMargin = 0;
            webParams.topMargin = webTop;
            previewWebView.setLayoutParams(webParams);
            previewWebView.setVisibility(View.VISIBLE);

            FrameLayout.LayoutParams splitParams = new FrameLayout.LayoutParams(usableW, splitterHitH);
            splitParams.gravity = Gravity.TOP | Gravity.LEFT;
            splitParams.leftMargin = 0;
            splitParams.topMargin = 0;
            splitterView.setLayoutParams(splitParams);
            splitterView.setVisibility(View.VISIBLE);
            splitterView.invalidate();
            previewOverlayContainer.requestLayout();

            cmdSetEditorViewportSize(usableRight, splitY);
        } else {
            int minPaneW = Math.min(usableW / 3, Math.round(80 * density));
            int splitX = usableLeft + Math.max(minPaneW, Math.min(usableW - minPaneW, Math.round(usableW * previewSplitRatio)));
            int splitterHitW = Math.round(24 * density);
            int halfSplitter = splitterHitW / 2;

            popupX = Math.max(usableLeft, splitX - halfSplitter);
            popupY = topMargin;
            popupW = Math.max(1, usableRight - popupX);
            popupH = availH;
            int webLeft = Math.max(0, splitX - popupX);
            int webW = Math.max(1, usableRight - splitX);

            FrameLayout.LayoutParams webParams = new FrameLayout.LayoutParams(webW, availH);
            webParams.gravity = Gravity.TOP | Gravity.LEFT;
            webParams.leftMargin = webLeft;
            webParams.topMargin = 0;
            previewWebView.setLayoutParams(webParams);
            previewWebView.setVisibility(View.VISIBLE);

            FrameLayout.LayoutParams splitParams = new FrameLayout.LayoutParams(splitterHitW, availH);
            splitParams.gravity = Gravity.TOP | Gravity.LEFT;
            splitParams.leftMargin = 0;
            splitParams.topMargin = 0;
            splitterView.setLayoutParams(splitParams);
            splitterView.setVisibility(View.VISIBLE);
            splitterView.invalidate();
            previewOverlayContainer.requestLayout();

            cmdSetEditorViewportSize(splitX, visibleBottom);
        }

        View anchor = rootView != null ? rootView : (getWindow() != null ? getWindow().getDecorView() : null);
        if (anchor != null && anchor.getWindowToken() != null && !isFinishing() && !isDestroyed()) {
            if (!previewPopup.isShowing()) {
                previewPopup.setWidth(popupW);
                previewPopup.setHeight(popupH);
                previewPopup.showAtLocation(anchor, Gravity.TOP | Gravity.LEFT, popupX, popupY);
            } else {
                previewPopup.update(popupX, popupY, popupW, popupH);
            }
        } else if (anchor != null) {
            anchor.post(this::updatePreviewLayout);
        }
    }

    public void toggleLivePreview() {
        isLivePreviewVisible = !isLivePreviewVisible;
        previewShellLoaded = false;
        pendingPreviewShellIsMdOrMermaid = false;
        pendingPreviewDomRefresh = false;
        updateToolbarToggleStates();
        if (isLivePreviewVisible) {
            updatePreviewLayout();
            updateLivePreviewContent(true);
        } else {
            updatePreviewLayout();
        }
    }

    private void updateLivePreviewContent(boolean forceFullReload) {
        if (!isLivePreviewVisible || previewWebView == null) return;
        boolean isDark = isDarkThemeActive();
        previewWebView.setBackgroundColor(isDark ? Color.BLACK : Color.WHITE);
        if (!forceFullReload) {
            if (previewShellLoaded) {
                String domJs = cmdGetPreviewDomUpdateJs(isDark);
                if (domJs != null && !domJs.isEmpty()) {
                    previewWebView.evaluateJavascript(domJs, v -> {
                        if (previewWebView != null) {
                            previewWebView.reapplyZoomIfNeeded();
                            previewWebView.postInvalidateOnAnimation();
                        }
                    });
                    return;
                }
            } else if (pendingPreviewShellIsMdOrMermaid) {
                pendingPreviewDomRefresh = true;
                return;
            }
        }
        String fullHtml = cmdGetPreviewHtml(isDark);
        previewShellLoaded = false;
        pendingPreviewShellIsMdOrMermaid = cmdIsLastPreviewMdOrMermaid();
        pendingPreviewDomRefresh = false;
        previewWebView.loadDataWithBaseURL("https://miu.local/", fullHtml != null ? fullHtml : "", "text/html", "UTF-8", null);
    }

    // Called from C++ via JNI when document content changes
    public void onNativeTextChanged() {
        if (!isLivePreviewVisible) return;
        mainHandler.removeCallbacks(debouncedPreviewUpdateRunnable);
        mainHandler.postDelayed(debouncedPreviewUpdateRunnable, 60);
    }

    private void actionToggleWordWrap() {
        cmdToggleWordWrap();
        updateToolbarToggleStates();
    }

    private void updateToolbarToggleStates() {
        if (previewToolbarBtn != null) {
            previewToolbarBtn.setTextColor(isLivePreviewVisible ? sysAccentColor : sysTextColor);
        }
        if (wordWrapToolbarBtn != null) {
            boolean ww = cmdIsWordWrapEnabled();
            wordWrapToolbarBtn.setTextColor(ww ? sysAccentColor : sysTextColor);
        }
    }

    public boolean handleEditorKeyCommand(int keyCode, KeyEvent event) {
        if (keyCode == KeyEvent.KEYCODE_P && (event.isCtrlPressed() || event.isMetaPressed()) && event.isShiftPressed()) {
            showCommandPalette(); return true;
        }
        if (keyCode == KeyEvent.KEYCODE_O && (event.isCtrlPressed() || event.isMetaPressed()) && event.isShiftPressed()) {
            showCommandPalette("@"); return true;
        }
        if (helpPopup != null && helpPopup.isShowing()) {
            closeHelpUI();
            if (keyCode == KeyEvent.KEYCODE_F1 || keyCode == KeyEvent.KEYCODE_ESCAPE) return true;
        }
        if (keyCode == KeyEvent.KEYCODE_F1) {
            showHelpUI();
            return true;
        }
        boolean isCtrl = event.isCtrlPressed() || event.isMetaPressed();
        boolean isShift = event.isShiftPressed();
        boolean isAlt = event.isAltPressed();

        if (keyCode == KeyEvent.KEYCODE_ESCAPE) {
            if (categoryPopup != null && categoryPopup.isShowing()) {
                dismissCategoryPopup();
                return true;
            }
            if (searchToolbar != null && searchToolbar.getVisibility() == View.VISIBLE) resetToolbarToMain();
            else cmdClearSelectionAndMultiCursor();
            return true;
        }

        // Alt + Z (Word Wrap) / Alt + P (Live Preview)
        if (isAlt && !isCtrl && !isShift) {
            if (keyCode == KeyEvent.KEYCODE_Z) { actionToggleWordWrap(); return true; }
            if (keyCode == KeyEvent.KEYCODE_P) { toggleLivePreview(); return true; }
        }

        // Rectangular selection / Multi-cursor / Line move / Line duplicate with Alt+Arrow
        if (isAlt) {
            if (isCtrl && !isShift) {
                if (keyCode == KeyEvent.KEYCODE_DPAD_UP) { cmdAddCursor(true); return true; }
                if (keyCode == KeyEvent.KEYCODE_DPAD_DOWN) { cmdAddCursor(false); return true; }
            } else if (isShift && !isCtrl) {
                if (keyCode == KeyEvent.KEYCODE_DPAD_UP) { cmdDuplicateLines(true); return true; }
                if (keyCode == KeyEvent.KEYCODE_DPAD_DOWN) { cmdDuplicateLines(false); return true; }
                if (keyCode == KeyEvent.KEYCODE_DPAD_LEFT) { cmdMoveRectSelection(0, -1); return true; }
                if (keyCode == KeyEvent.KEYCODE_DPAD_RIGHT) { cmdMoveRectSelection(0, 1); return true; }
            } else if (!isCtrl && !isShift) {
                if (keyCode == KeyEvent.KEYCODE_DPAD_UP) { cmdMoveLines(true); return true; }
                if (keyCode == KeyEvent.KEYCODE_DPAD_DOWN) { cmdMoveLines(false); return true; }
            }
            if (isCtrl && isShift) {
                if (keyCode == KeyEvent.KEYCODE_DPAD_UP) { cmdMoveRectSelection(-1, 0); return true; }
                if (keyCode == KeyEvent.KEYCODE_DPAD_DOWN) { cmdMoveRectSelection(1, 0); return true; }
                if (keyCode == KeyEvent.KEYCODE_DPAD_LEFT) { cmdMoveRectSelection(0, -1); return true; }
                if (keyCode == KeyEvent.KEYCODE_DPAD_RIGHT) { cmdMoveRectSelection(0, 1); return true; }
            }
        }

        if (isCtrl) {
            switch (keyCode) {
                case KeyEvent.KEYCODE_N: actionNewDocument(); return true;
                case KeyEvent.KEYCODE_O:
                    if (isShift) actionOpenRecent();
                    else actionOpenDocument();
                    return true;
                case KeyEvent.KEYCODE_S:
                    if (isShift) actionSaveAsDocument(null);
                    else actionSaveDocument(null);
                    return true;
                case KeyEvent.KEYCODE_F: openSearchUI(false); return true;
                case KeyEvent.KEYCODE_H:
                case KeyEvent.KEYCODE_R: openSearchUI(true); return true;
                case KeyEvent.KEYCODE_G:
                case KeyEvent.KEYCODE_J: actionGoTo(); return true;
                case KeyEvent.KEYCODE_Z:
                    if (isShift) cmdRedo();
                    else cmdUndo();
                    return true;
                case KeyEvent.KEYCODE_Y:
                    cmdRedo();
                    return true;
                case KeyEvent.KEYCODE_A: cmdSelectAll(); return true;
                case KeyEvent.KEYCODE_X: actionCut(); return true;
                case KeyEvent.KEYCODE_C: actionCopy(); return true;
                case KeyEvent.KEYCODE_V: actionPaste(); return true;
                case KeyEvent.KEYCODE_D: cmdSelectNextOccurrence(); return true;
                case KeyEvent.KEYCODE_B:
                case KeyEvent.KEYCODE_RIGHT_BRACKET:
                    cmdJumpToBracket(isShift);
                    return true;
                case KeyEvent.KEYCODE_K:
                    if (isShift) { cmdDeleteLine(); return true; }
                    break;
                case KeyEvent.KEYCODE_U:
                    cmdConvertCase(!isShift);
                    return true;
                case KeyEvent.KEYCODE_SLASH:
                    cmdToggleComment();
                    return true;
                case KeyEvent.KEYCODE_PLUS:
                case KeyEvent.KEYCODE_EQUALS:
                case KeyEvent.KEYCODE_NUMPAD_ADD:
                    cmdZoom(1);
                    return true;
                case KeyEvent.KEYCODE_MINUS:
                case KeyEvent.KEYCODE_NUMPAD_SUBTRACT:
                    cmdZoom(-1);
                    return true;
                case KeyEvent.KEYCODE_0:
                case KeyEvent.KEYCODE_NUMPAD_0:
                    cmdZoom(0);
                    return true;
            }
        }

        if (keyCode == KeyEvent.KEYCODE_DPAD_LEFT) { cmdMoveCursor(0, isCtrl, isShift); return true; }
        if (keyCode == KeyEvent.KEYCODE_DPAD_RIGHT) { cmdMoveCursor(1, isCtrl, isShift); return true; }
        if (keyCode == KeyEvent.KEYCODE_DPAD_UP) { cmdMoveCursor(2, isCtrl, isShift); return true; }
        if (keyCode == KeyEvent.KEYCODE_DPAD_DOWN) { cmdMoveCursor(3, isCtrl, isShift); return true; }
        if (keyCode == KeyEvent.KEYCODE_PAGE_UP) { cmdPageMove(true, isShift); return true; }
        if (keyCode == KeyEvent.KEYCODE_PAGE_DOWN) { cmdPageMove(false, isShift); return true; }
        if (keyCode == KeyEvent.KEYCODE_TAB) { cmdIndentLines(isShift); return true; }
        if (keyCode == KeyEvent.KEYCODE_FORWARD_DEL) { deleteForwardText(); return true; }
        if (keyCode == KeyEvent.KEYCODE_DEL) { deleteSurroundingText(); return true; }
        if (keyCode == KeyEvent.KEYCODE_MOVE_HOME) { cmdMoveHomeEnd(true, isCtrl, isShift); return true; }
        if (keyCode == KeyEvent.KEYCODE_MOVE_END) { cmdMoveHomeEnd(false, isCtrl, isShift); return true; }
        if (isShift && keyCode == KeyEvent.KEYCODE_INSERT) { actionPaste(); return true; }
        if (keyCode == KeyEvent.KEYCODE_F3) {
            if (searchField == null || searchField.getText().toString().isEmpty()) openSearchUI(false);
            else actionFind(!isShift);
            return true;
        }
        if (!isCtrl && (keyCode == KeyEvent.KEYCODE_ENTER || keyCode == KeyEvent.KEYCODE_NUMPAD_ENTER)) {
            commitText("\n");
            return true;
        }
        return false;
    }

    @Override public boolean onKeyShortcut(int keyCode, KeyEvent event) {
        // The native query field owns shortcuts while the palette is open.
        if (commandPaletteOverlay != null) return super.onKeyShortcut(keyCode, event);
        if (handleEditorKeyCommand(keyCode, event)) return true;
        return super.onKeyShortcut(keyCode, event);
    }

    @Override
    public boolean dispatchGenericMotionEvent(android.view.MotionEvent event) {
        if (event.getAction() == android.view.MotionEvent.ACTION_SCROLL) {
            int metaState = event.getMetaState();
            boolean isCtrlPressed = (metaState & KeyEvent.META_CTRL_ON) != 0;
            boolean isMetaPressed = (metaState & KeyEvent.META_META_ON) != 0;
            if (isCtrlPressed || isMetaPressed) {
                float vScroll = event.getAxisValue(android.view.MotionEvent.AXIS_VSCROLL);
                if (vScroll > 0) {
                    cmdZoom(1);
                } else if (vScroll < 0) {
                    cmdZoom(-1);
                }
                return true;
            }
        }
        return super.dispatchGenericMotionEvent(event);
    }

    private void applyFocusListenerToAll(View view, View.OnFocusChangeListener listener) {
        if (view.isFocusable()) {
            view.setOnFocusChangeListener(listener);
        }
        if (view instanceof ViewGroup) {
            ViewGroup vg = (ViewGroup) view;
            for (int i = 0; i < vg.getChildCount(); i++) {
                applyFocusListenerToAll(vg.getChildAt(i), listener);
            }
        }
    }

    private static class ToolbarIconDrawable extends android.graphics.drawable.Drawable {
        static final int ICON_FILE = 1;
        static final int ICON_EDIT = 2;
        static final int ICON_FIND = 3;
        static final int ICON_VIEW = 4;
        static final int ICON_UNDO = 5;
        static final int ICON_REDO = 6;
        static final int ICON_TAB = 7;
        static final int ICON_NEW = 8;
        static final int ICON_OPEN = 9;
        static final int ICON_RECENT = 10;
        static final int ICON_SAVE = 11;
        static final int ICON_SAVE_AS = 12;
        static final int ICON_CUT = 13;
        static final int ICON_COPY = 14;
        static final int ICON_PASTE = 15;
        static final int ICON_SELECT_ALL = 16;
        static final int ICON_COMMENT = 17;
        static final int ICON_REPLACE = 18;
        static final int ICON_GOTO = 19;
        static final int ICON_TOP = 20;
        static final int ICON_BOTTOM = 21;
        static final int ICON_PREVIEW = 22;
        static final int ICON_WRAP = 23;
        static final int ICON_HELP = 24;
        static final int ICON_CLEAR = 25;
        static final int ICON_CHECK = 26;
        static final int ICON_CHEVRON_RIGHT = 27;

        private final int iconType;
        private final int sizePx;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final android.graphics.Path path = new android.graphics.Path();
        private final RectF oval = new RectF();

        ToolbarIconDrawable(int iconType, int sizePx, int color) {
            this.iconType = iconType;
            this.sizePx = sizePx;
            paint.setColor(color);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeCap(Paint.Cap.ROUND);
            paint.setStrokeJoin(Paint.Join.ROUND);
        }

        void setColor(int color) {
            if (paint.getColor() != color) {
                paint.setColor(color);
                invalidateSelf();
            }
        }

        @Override public int getIntrinsicWidth() { return sizePx; }
        @Override public int getIntrinsicHeight() { return sizePx; }

        @Override
        public void draw(Canvas canvas) {
            android.graphics.Rect b = getBounds();
            if (b.width() <= 0 || b.height() <= 0) return;
            float s = Math.min(b.width(), b.height()) / 24.0f;
            float ox = b.left + (b.width() - 24.0f * s) * 0.5f;
            float oy = b.top + (b.height() - 24.0f * s) * 0.5f;
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(Math.max(1.5f, 2.0f * s));
            path.reset();

            canvas.save();
            canvas.translate(ox, oy);
            switch (iconType) {
                case ICON_FILE:
                    path.moveTo(6*s, 3*s); path.lineTo(14*s, 3*s); path.lineTo(18*s, 7*s);
                    path.lineTo(18*s, 20.5f*s); path.lineTo(6*s, 20.5f*s); path.close();
                    path.moveTo(13.5f*s, 3*s); path.lineTo(13.5f*s, 7.5f*s); path.lineTo(18*s, 7.5f*s);
                    path.moveTo(9*s, 12*s); path.lineTo(15*s, 12*s);
                    path.moveTo(9*s, 16*s); path.lineTo(15*s, 16*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_EDIT:
                    path.moveTo(16.2f*s, 3.8f*s); path.lineTo(20.2f*s, 7.8f*s);
                    path.lineTo(8.2f*s, 19.8f*s); path.lineTo(4*s, 20*s); path.lineTo(4.2f*s, 15.8f*s); path.close();
                    path.moveTo(13.8f*s, 6.2f*s); path.lineTo(17.8f*s, 10.2f*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_FIND:
                    canvas.drawCircle(10.5f*s, 10.5f*s, 6.2f*s, paint);
                    canvas.drawLine(15.0f*s, 15.0f*s, 20.2f*s, 20.2f*s, paint);
                    break;
                case ICON_VIEW:
                    path.moveTo(2.5f*s, 12*s); path.quadTo(12*s, 4.2f*s, 21.5f*s, 12*s);
                    path.quadTo(12*s, 19.8f*s, 2.5f*s, 12*s);
                    canvas.drawPath(path, paint);
                    canvas.drawCircle(12*s, 12*s, 2.7f*s, paint);
                    break;
                case ICON_UNDO:
                    path.moveTo(9*s, 5.5f*s); path.lineTo(4.5f*s, 10*s); path.lineTo(9*s, 14.5f*s);
                    path.moveTo(5*s, 10*s); path.lineTo(14.5f*s, 10*s);
                    oval.set(10*s, 10*s, 19*s, 19*s);
                    path.arcTo(oval, -90, 180, false);
                    path.lineTo(9*s, 19*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_REDO:
                    path.moveTo(15*s, 5.5f*s); path.lineTo(19.5f*s, 10*s); path.lineTo(15*s, 14.5f*s);
                    path.moveTo(19*s, 10*s); path.lineTo(9.5f*s, 10*s);
                    oval.set(5*s, 10*s, 14*s, 19*s);
                    path.arcTo(oval, -90, -180, false);
                    path.lineTo(15*s, 19*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_TAB:
                    path.moveTo(3.5f*s, 12*s); path.lineTo(16.5f*s, 12*s);
                    path.moveTo(12*s, 7.5f*s); path.lineTo(16.8f*s, 12*s); path.lineTo(12*s, 16.5f*s);
                    path.moveTo(20*s, 6*s); path.lineTo(20*s, 18*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_NEW:
                    path.moveTo(5.5f*s, 3*s); path.lineTo(13.5f*s, 3*s); path.lineTo(18*s, 7.5f*s);
                    path.lineTo(18*s, 20.5f*s); path.lineTo(5.5f*s, 20.5f*s); path.close();
                    path.moveTo(13.2f*s, 3*s); path.lineTo(13.2f*s, 7.8f*s); path.lineTo(18*s, 7.8f*s);
                    path.moveTo(11.8f*s, 11.2f*s); path.lineTo(11.8f*s, 16.8f*s);
                    path.moveTo(9.0f*s, 14.0f*s); path.lineTo(14.6f*s, 14.0f*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_OPEN:
                    path.moveTo(3*s, 6*s); path.lineTo(9.2f*s, 6*s); path.lineTo(11.2f*s, 8.5f*s);
                    path.lineTo(21*s, 8.5f*s); path.lineTo(21*s, 19*s); path.lineTo(3*s, 19*s); path.close();
                    canvas.drawPath(path, paint);
                    break;
                case ICON_RECENT:
                    canvas.drawCircle(12*s, 12*s, 8.2f*s, paint);
                    path.moveTo(12*s, 7.5f*s); path.lineTo(12*s, 12.2f*s); path.lineTo(15.5f*s, 14.2f*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_SAVE:
                    path.moveTo(4*s, 14*s); path.lineTo(4*s, 19.5f*s); path.lineTo(20*s, 19.5f*s); path.lineTo(20*s, 14*s);
                    path.moveTo(12*s, 4*s); path.lineTo(12*s, 15*s);
                    path.moveTo(8*s, 11*s); path.lineTo(12*s, 15*s); path.lineTo(16*s, 11*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_SAVE_AS:
                    path.moveTo(7.5f*s, 17*s); path.lineTo(7.5f*s, 20.5f*s); path.lineTo(21*s, 20.5f*s); path.lineTo(21*s, 14.5f*s);
                    path.moveTo(3*s, 12.5f*s); path.lineTo(3*s, 17*s); path.lineTo(17*s, 17*s); path.lineTo(17*s, 12.5f*s);
                    path.moveTo(10*s, 3.5f*s); path.lineTo(10*s, 13*s);
                    path.moveTo(6.5f*s, 9.5f*s); path.lineTo(10*s, 13*s); path.lineTo(13.5f*s, 9.5f*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_CUT:
                    canvas.drawCircle(6.5f*s, 17.5f*s, 2.5f*s, paint);
                    canvas.drawCircle(17.5f*s, 17.5f*s, 2.5f*s, paint);
                    path.moveTo(8.5f*s, 15.5f*s); path.lineTo(18.5f*s, 4.5f*s);
                    path.moveTo(15.5f*s, 15.5f*s); path.lineTo(5.5f*s, 4.5f*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_COPY:
                    path.moveTo(8.5f*s, 8.5f*s); path.lineTo(19.5f*s, 8.5f*s); path.lineTo(19.5f*s, 20.5f*s); path.lineTo(8.5f*s, 20.5f*s); path.close();
                    path.moveTo(15.5f*s, 8.5f*s); path.lineTo(15.5f*s, 4*s); path.lineTo(4.5f*s, 4*s); path.lineTo(4.5f*s, 16*s); path.lineTo(8.5f*s, 16*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_PASTE:
                    path.moveTo(9*s, 4*s); path.lineTo(15*s, 4*s); path.lineTo(15*s, 7.2f*s); path.lineTo(9*s, 7.2f*s); path.close();
                    path.moveTo(9*s, 5.5f*s); path.lineTo(5.5f*s, 5.5f*s); path.lineTo(5.5f*s, 20.5f*s);
                    path.lineTo(18.5f*s, 20.5f*s); path.lineTo(18.5f*s, 5.5f*s); path.lineTo(15*s, 5.5f*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_SELECT_ALL:
                    path.moveTo(4*s, 8*s); path.lineTo(4*s, 4*s); path.lineTo(8*s, 4*s);
                    path.moveTo(16*s, 4*s); path.lineTo(20*s, 4*s); path.lineTo(20*s, 8*s);
                    path.moveTo(20*s, 16*s); path.lineTo(20*s, 20*s); path.lineTo(16*s, 20*s);
                    path.moveTo(8*s, 20*s); path.lineTo(4*s, 20*s); path.lineTo(4*s, 16*s);
                    path.moveTo(8.5f*s, 8.5f*s); path.lineTo(15.5f*s, 8.5f*s); path.lineTo(15.5f*s, 15.5f*s); path.lineTo(8.5f*s, 15.5f*s); path.close();
                    canvas.drawPath(path, paint);
                    break;
                case ICON_COMMENT:
                    path.moveTo(8*s, 7.5f*s); path.lineTo(3.5f*s, 12*s); path.lineTo(8*s, 16.5f*s);
                    path.moveTo(13.8f*s, 6*s); path.lineTo(10.2f*s, 18*s);
                    path.moveTo(16*s, 7.5f*s); path.lineTo(20.5f*s, 12*s); path.lineTo(16*s, 16.5f*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_REPLACE:
                    path.moveTo(4*s, 8.5f*s); path.lineTo(19.5f*s, 8.5f*s);
                    path.moveTo(15.5f*s, 5*s); path.lineTo(19.5f*s, 8.5f*s); path.lineTo(15.5f*s, 12*s);
                    path.moveTo(20*s, 15.5f*s); path.lineTo(4.5f*s, 15.5f*s);
                    path.moveTo(8.5f*s, 12*s); path.lineTo(4.5f*s, 15.5f*s); path.lineTo(8.5f*s, 19*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_GOTO:
                    path.moveTo(9.5f*s, 4.5f*s); path.lineTo(7.5f*s, 19.5f*s);
                    path.moveTo(16.5f*s, 4.5f*s); path.lineTo(14.5f*s, 19.5f*s);
                    path.moveTo(4.5f*s, 9.5f*s); path.lineTo(19.5f*s, 9.5f*s);
                    path.moveTo(4.5f*s, 14.5f*s); path.lineTo(19.5f*s, 14.5f*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_TOP:
                    path.moveTo(5*s, 4.5f*s); path.lineTo(19*s, 4.5f*s);
                    path.moveTo(12*s, 20*s); path.lineTo(12*s, 8*s);
                    path.moveTo(7.5f*s, 12.5f*s); path.lineTo(12*s, 8*s); path.lineTo(16.5f*s, 12.5f*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_BOTTOM:
                    path.moveTo(5*s, 19.5f*s); path.lineTo(19*s, 19.5f*s);
                    path.moveTo(12*s, 4*s); path.lineTo(12*s, 16*s);
                    path.moveTo(7.5f*s, 11.5f*s); path.lineTo(12*s, 16*s); path.lineTo(16.5f*s, 11.5f*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_PREVIEW:
                    oval.set(3.5f*s, 5*s, 20.5f*s, 19*s);
                    canvas.drawRoundRect(oval, 2.2f*s, 2.2f*s, paint);
                    canvas.drawLine(12*s, 5*s, 12*s, 19*s, paint);
                    break;
                case ICON_WRAP:
                    path.moveTo(4*s, 7*s); path.lineTo(15*s, 7*s);
                    oval.set(11*s, 7*s, 19*s, 15*s);
                    path.arcTo(oval, -90, 180, false);
                    path.lineTo(6.5f*s, 15*s);
                    path.moveTo(10.5f*s, 11.5f*s); path.lineTo(6.5f*s, 15*s); path.lineTo(10.5f*s, 18.5f*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_HELP:
                    canvas.drawCircle(12*s, 12*s, 8.5f*s, paint);
                    path.moveTo(9.8f*s, 9.5f*s);
                    oval.set(9.5f*s, 7.2f*s, 14.5f*s, 11.8f*s);
                    path.arcTo(oval, 190, 230, false);
                    path.quadTo(12*s, 12.6f*s, 12*s, 14.0f*s);
                    canvas.drawPath(path, paint);
                    paint.setStyle(Paint.Style.FILL);
                    canvas.drawCircle(12*s, 17.2f*s, 1.15f*s, paint);
                    break;
                case ICON_CLEAR:
                    path.moveTo(5*s, 6.5f*s); path.lineTo(19*s, 6.5f*s);
                    path.moveTo(9.5f*s, 6.5f*s); path.lineTo(9.5f*s, 4.5f*s); path.lineTo(14.5f*s, 4.5f*s); path.lineTo(14.5f*s, 6.5f*s);
                    path.moveTo(6.8f*s, 6.5f*s); path.lineTo(7.8f*s, 19.5f*s); path.lineTo(16.2f*s, 19.5f*s); path.lineTo(17.2f*s, 6.5f*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_CHECK:
                    path.moveTo(5*s, 12.5f*s); path.lineTo(10*s, 17.5f*s); path.lineTo(19*s, 7.5f*s);
                    canvas.drawPath(path, paint);
                    break;
                case ICON_CHEVRON_RIGHT:
                    path.moveTo(9.5f*s, 6.5f*s); path.lineTo(15*s, 12*s); path.lineTo(9.5f*s, 17.5f*s);
                    canvas.drawPath(path, paint);
                    break;
            }
            canvas.restore();
        }

        @Override public void setAlpha(int alpha) { paint.setAlpha(alpha); invalidateSelf(); }
        @Override public void setColorFilter(android.graphics.ColorFilter colorFilter) { paint.setColorFilter(colorFilter); invalidateSelf(); }
        @Override public int getOpacity() { return android.graphics.PixelFormat.TRANSLUCENT; }
    }

    private int getToolbarPillBgColor() {
        boolean isDark = isDarkThemeActive();
        int r = Color.red(sysGutterBgColor);
        int g = Color.green(sysGutterBgColor);
        int b = Color.blue(sysGutterBgColor);
        if (isDark) {
            r = Math.min(255, r + 18);
            g = Math.min(255, g + 18);
            b = Math.min(255, b + 20);
            return Color.argb(246, r, g, b);
        } else {
            r = Math.min(255, r + 6);
            g = Math.min(255, g + 6);
            b = Math.min(255, b + 6);
            return Color.argb(248, r, g, b);
        }
    }

    private int getToolbarBorderColor() {
        return (sysGutterTextColor & 0x00FFFFFF) | 0x55000000;
    }

    private void applyCategoryBtnBackground(View btn, boolean isActive) {
        float density = getResources().getDisplayMetrics().density;
        if (isActive) {
            GradientDrawable activeBg = new GradientDrawable();
            activeBg.setColor(isDarkThemeActive() ? 0x38FFFFFF : 0x20000000);
            activeBg.setCornerRadius(8 * density);
            btn.setBackground(activeBg);
        } else {
            TypedValue outValue = new TypedValue();
            getTheme().resolveAttribute(android.R.attr.selectableItemBackgroundBorderless, outValue, true);
            btn.setBackgroundResource(outValue.resourceId);
        }
    }

    public void dismissCategoryPopup() {
        if (categoryPopup != null) {
            if (categoryPopup.isShowing()) {
                categoryPopup.dismiss();
            }
            categoryPopup = null;
        }
        if (activeCategoryButton != null) {
            applyCategoryBtnBackground(activeCategoryButton, false);
            activeCategoryButton = null;
        }
        activeCategoryIndex = -1;
    }

    private static class CategoryMenuItem {
        final String title;
        final int iconType;
        final boolean isDivider;
        final boolean isChecked;
        final boolean hasSubmenu;
        final boolean isEnabled;
        final Runnable action;

        CategoryMenuItem(String title, int iconType, boolean isChecked, boolean hasSubmenu, boolean isEnabled, Runnable action) {
            this.title = title;
            this.iconType = iconType;
            this.isDivider = false;
            this.isChecked = isChecked;
            this.hasSubmenu = hasSubmenu;
            this.isEnabled = isEnabled;
            this.action = action;
        }

        static CategoryMenuItem divider() {
            return new CategoryMenuItem(null, 0, false, false, false, null, true);
        }

        private CategoryMenuItem(String title, int iconType, boolean isChecked, boolean hasSubmenu, boolean isEnabled, Runnable action, boolean isDivider) {
            this.title = title;
            this.iconType = iconType;
            this.isDivider = isDivider;
            this.isChecked = isChecked;
            this.hasSubmenu = hasSubmenu;
            this.isEnabled = isEnabled;
            this.action = action;
        }
    }

    private void showCategoryPopup(int categoryIndex, View anchorBtn) {
        if (helpPopup != null && helpPopup.isShowing()) {
            closeHelpUI();
        }
        if (categoryPopup != null && categoryPopup.isShowing() && activeCategoryIndex == categoryIndex) {
            dismissCategoryPopup();
            return;
        }
        dismissCategoryPopup();

        List<CategoryMenuItem> items = new ArrayList<>();
        if (categoryIndex == 0) {
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_new"), ToolbarIconDrawable.ICON_NEW, false, false, true, () -> {
                dismissCategoryPopup();
                actionNewDocument();
            }));
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_open"), ToolbarIconDrawable.ICON_OPEN, false, false, true, () -> {
                dismissCategoryPopup();
                actionOpenDocument();
            }));
            items.add(new CategoryMenuItem(getStringResourceByName("menu_open_recent"), ToolbarIconDrawable.ICON_RECENT, false, true, true, () -> {
                showCategoryPopup(4, anchorBtn);
            }));
            items.add(CategoryMenuItem.divider());
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_save"), ToolbarIconDrawable.ICON_SAVE, false, false, true, () -> {
                dismissCategoryPopup();
                actionSaveDocument(null);
            }));
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_save_as"), ToolbarIconDrawable.ICON_SAVE_AS, false, false, true, () -> {
                dismissCategoryPopup();
                actionSaveAsDocument(null);
            }));
        } else if (categoryIndex == 4) {
            List<Uri> recents = getRecentUris();
            if (recents.isEmpty()) {
                items.add(new CategoryMenuItem(getStringResourceByName("menu_no_recent"), ToolbarIconDrawable.ICON_RECENT, false, false, false, null));
            } else {
                for (Uri uri : recents) {
                    final Uri selectedUri = uri;
                    items.add(new CategoryMenuItem(getFileName(uri), ToolbarIconDrawable.ICON_FILE, false, false, true, () -> {
                        dismissCategoryPopup();
                        confirmSaveIfNeeded(() -> loadDocumentFromUri(selectedUri));
                    }));
                }
                items.add(CategoryMenuItem.divider());
                items.add(new CategoryMenuItem(getStringResourceByName("menu_clear_recent"), ToolbarIconDrawable.ICON_CLEAR, false, false, true, () -> {
                    dismissCategoryPopup();
                    clearRecentUris();
                }));
            }
        } else if (categoryIndex == 1) {
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_undo"), ToolbarIconDrawable.ICON_UNDO, false, false, true, () -> {
                dismissCategoryPopup();
                cmdUndo();
            }));
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_redo"), ToolbarIconDrawable.ICON_REDO, false, false, true, () -> {
                dismissCategoryPopup();
                cmdRedo();
            }));
            items.add(CategoryMenuItem.divider());
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_cut"), ToolbarIconDrawable.ICON_CUT, false, false, true, () -> {
                dismissCategoryPopup();
                actionCut();
            }));
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_copy"), ToolbarIconDrawable.ICON_COPY, false, false, true, () -> {
                dismissCategoryPopup();
                actionCopy();
            }));
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_paste"), ToolbarIconDrawable.ICON_PASTE, false, false, true, () -> {
                dismissCategoryPopup();
                actionPaste();
            }));
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_select_all"), ToolbarIconDrawable.ICON_SELECT_ALL, false, false, true, () -> {
                dismissCategoryPopup();
                cmdSelectAll();
            }));
            items.add(CategoryMenuItem.divider());
            items.add(new CategoryMenuItem(getStringResourceByName("menu_toggle_comment"), ToolbarIconDrawable.ICON_COMMENT, false, false, true, () -> {
                dismissCategoryPopup();
                cmdToggleComment();
            }));
        } else if (categoryIndex == 2) {
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_find"), ToolbarIconDrawable.ICON_FIND, false, false, true, () -> {
                dismissCategoryPopup();
                openSearchUI(false);
            }));
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_replace"), ToolbarIconDrawable.ICON_REPLACE, false, false, true, () -> {
                dismissCategoryPopup();
                openSearchUI(true);
            }));
            items.add(CategoryMenuItem.divider());
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_goto"), ToolbarIconDrawable.ICON_GOTO, false, false, true, () -> {
                dismissCategoryPopup();
                actionGoTo();
            }));
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_top"), ToolbarIconDrawable.ICON_TOP, false, false, true, () -> {
                dismissCategoryPopup();
                cmdTop();
            }));
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_bottom"), ToolbarIconDrawable.ICON_BOTTOM, false, false, true, () -> {
                dismissCategoryPopup();
                cmdBottom();
            }));
        } else if (categoryIndex == 3) {
            boolean ww = cmdIsWordWrapEnabled();
            items.add(new CategoryMenuItem(getStringResourceByName("menu_live_preview"), ToolbarIconDrawable.ICON_PREVIEW, isLivePreviewVisible, false, true, () -> {
                dismissCategoryPopup();
                toggleLivePreview();
            }));
            items.add(new CategoryMenuItem(getStringResourceByName("menu_word_wrap"), ToolbarIconDrawable.ICON_WRAP, ww, false, true, () -> {
                dismissCategoryPopup();
                actionToggleWordWrap();
            }));
            items.add(CategoryMenuItem.divider());
            items.add(new CategoryMenuItem(getStringResourceByName("toolbar_help"), ToolbarIconDrawable.ICON_HELP, false, false, true, () -> {
                dismissCategoryPopup();
                if (helpPopup != null && helpPopup.isShowing()) closeHelpUI();
                else showHelpUI();
            }));
        }

        float density = getResources().getDisplayMetrics().density;
        int screenW = getWindowFullWidth();
        int screenH = getWindowFullHeight();
        int toolbarH = (toolbarPopup != null && toolbarPopup.getContentView() != null && toolbarPopup.getContentView().getHeight() > 0)
                ? toolbarPopup.getContentView().getHeight()
                : Math.round(46 * density);
        int bottomOffset = lastKeyboardHeight + toolbarH + Math.round(4 * density);
        int maxPopupH = Math.max(Math.round(140 * density), screenH - bottomOffset - currentCppTopMargin - Math.round(12 * density));

        FrameLayout outerShadowWrap = new FrameLayout(this);
        int shadowPad = Math.round(6 * density);
        outerShadowWrap.setPadding(shadowPad, shadowPad, shadowPad, shadowPad);

        android.widget.ScrollView menuScroll = new android.widget.ScrollView(this);
        menuScroll.setVerticalScrollBarEnabled(false);
        menuScroll.setOverScrollMode(View.OVER_SCROLL_NEVER);
        GradientDrawable menuBg = new GradientDrawable();
        menuBg.setColor(getToolbarPillBgColor());
        menuBg.setCornerRadius(13 * density);
        menuBg.setStroke(Math.max(1, Math.round(0.7f * density)), getToolbarBorderColor());
        menuScroll.setBackground(menuBg);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.LOLLIPOP) {
            menuScroll.setElevation(8 * density);
            menuScroll.setClipToOutline(true);
        }

        LinearLayout menuList = new LinearLayout(this);
        menuList.setOrientation(LinearLayout.VERTICAL);
        int listPadV = Math.round(4 * density);
        menuList.setPadding(0, listPadV, 0, listPadV);

        int iconSizePx = Math.round(17 * density);
        int trailIconPx = Math.round(15 * density);
        int rowPadH = Math.round(14 * density);
        int rowMinH = Math.round(40 * density);
        int minMenuW = Math.round(180 * density);
        int maxMenuW = Math.min(Math.round(280 * density), screenW - Math.round(16 * density));

        for (CategoryMenuItem item : items) {
            if (item.isDivider) {
                View div = new View(this);
                div.setBackgroundColor(getToolbarBorderColor());
                LinearLayout.LayoutParams dlp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Math.max(1, Math.round(0.6f * density)));
                dlp.topMargin = Math.round(3 * density);
                dlp.bottomMargin = Math.round(3 * density);
                menuList.addView(div, dlp);
                continue;
            }
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setMinimumHeight(rowMinH);
            row.setPadding(rowPadH, Math.round(7 * density), rowPadH, Math.round(7 * density));
            int itemColor = !item.isEnabled
                    ? ((sysTextColor & 0x00FFFFFF) | 0x66000000)
                    : (item.isChecked ? sysAccentColor : sysTextColor);

            if (item.iconType != 0) {
                android.widget.ImageView iconView = new android.widget.ImageView(this);
                iconView.setImageDrawable(new ToolbarIconDrawable(item.iconType, iconSizePx, itemColor));
                LinearLayout.LayoutParams ilp = new LinearLayout.LayoutParams(iconSizePx, iconSizePx);
                ilp.rightMargin = Math.round(11 * density);
                row.addView(iconView, ilp);
            }

            TextView labelView = new TextView(this);
            labelView.setText(item.title);
            labelView.setTextColor(itemColor);
            labelView.setTextSize(14.0f);
            labelView.setSingleLine(true);
            labelView.setEllipsize(android.text.TextUtils.TruncateAt.MIDDLE);
            if (item.isChecked) {
                labelView.setTypeface(null, android.graphics.Typeface.BOLD);
            }
            LinearLayout.LayoutParams llp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f);
            row.addView(labelView, llp);

            if (item.isChecked || item.hasSubmenu) {
                android.widget.ImageView trailView = new android.widget.ImageView(this);
                int trailType = item.isChecked ? ToolbarIconDrawable.ICON_CHECK : ToolbarIconDrawable.ICON_CHEVRON_RIGHT;
                int trailColor = item.isChecked ? sysAccentColor : ((sysTextColor & 0x00FFFFFF) | 0x99000000);
                trailView.setImageDrawable(new ToolbarIconDrawable(trailType, trailIconPx, trailColor));
                LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(trailIconPx, trailIconPx);
                tlp.leftMargin = Math.round(10 * density);
                row.addView(trailView, tlp);
            }

            if (item.isEnabled && item.action != null) {
                TypedValue outValue = new TypedValue();
                getTheme().resolveAttribute(android.R.attr.selectableItemBackground, outValue, true);
                row.setBackgroundResource(outValue.resourceId);
                row.setClickable(true);
                row.setOnClickListener(v -> item.action.run());
            } else {
                row.setEnabled(false);
            }
            menuList.addView(row, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        }

        menuScroll.addView(menuList, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        menuList.measure(
                View.MeasureSpec.makeMeasureSpec(maxMenuW, View.MeasureSpec.AT_MOST),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED)
        );
        int desiredW = Math.max(minMenuW, Math.min(maxMenuW, menuList.getMeasuredWidth() + Math.round(16 * density)));
        menuList.measure(
                View.MeasureSpec.makeMeasureSpec(desiredW, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED)
        );
        int desiredH = Math.min(maxPopupH, menuList.getMeasuredHeight());

        FrameLayout.LayoutParams sParams = new FrameLayout.LayoutParams(desiredW, desiredH);
        outerShadowWrap.addView(menuScroll, sParams);

        int popupW = desiredW + shadowPad * 2;
        int popupH = desiredH + shadowPad * 2;

        categoryPopup = new PopupWindow(outerShadowWrap, popupW, popupH);
        categoryPopup.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        categoryPopup.setFocusable(false);
        categoryPopup.setTouchable(true);
        categoryPopup.setOutsideTouchable(true);
        categoryPopup.setInputMethodMode(PopupWindow.INPUT_METHOD_NOT_NEEDED);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            categoryPopup.setIsClippedToScreen(true);
        }

        activeCategoryIndex = categoryIndex;
        activeCategoryButton = anchorBtn;
        if (anchorBtn != null) {
            applyCategoryBtnBackground(anchorBtn, true);
        }
        categoryPopup.setOnDismissListener(() -> {
            if (activeCategoryButton != null) {
                applyCategoryBtnBackground(activeCategoryButton, false);
                activeCategoryButton = null;
            }
            activeCategoryIndex = -1;
        });

        int[] anchorLoc = new int[2];
        int[] rootLoc = new int[2];
        if (anchorBtn != null) {
            anchorBtn.getLocationOnScreen(anchorLoc);
        }
        if (rootView != null) {
            rootView.getLocationOnScreen(rootLoc);
        }
        int popupX = (anchorLoc[0] - rootLoc[0]) - shadowPad;
        int minX = Math.round(4 * density);
        int maxX = Math.max(minX, screenW - popupW - minX);
        popupX = Math.max(minX, Math.min(maxX, popupX));
        int popupBottomY = Math.max(0, bottomOffset - shadowPad);

        if (rootView != null && rootView.getWindowToken() != null) {
            categoryPopup.showAtLocation(rootView, Gravity.BOTTOM | Gravity.LEFT, popupX, popupBottomY);
        }
    }

    private View createPillSeparator() {
        float density = getResources().getDisplayMetrics().density;
        FrameLayout sepWrap = new FrameLayout(this);
        LinearLayout.LayoutParams wrapParams = new LinearLayout.LayoutParams(Math.max(1, Math.round(0.6f * density)), ViewGroup.LayoutParams.MATCH_PARENT);
        sepWrap.setLayoutParams(wrapParams);
        View line = new View(this);
        line.setTag("pillSep");
        line.setBackgroundColor(getToolbarBorderColor());
        FrameLayout.LayoutParams lineParams = new FrameLayout.LayoutParams( ViewGroup.LayoutParams.MATCH_PARENT, Math.round(20 * density), Gravity.CENTER);
        sepWrap.addView(line, lineParams);
        return sepWrap;
    }

    private TextView createCategoryToolbarButton(String title, int iconType, int categoryIndex) {
        float density = getResources().getDisplayMetrics().density;
        TextView btn = new TextView(this);
        btn.setTextColor(sysTextColor);
        btn.setText(title);
        btn.setGravity(Gravity.CENTER);
        btn.setTextSize(TypedValue.COMPLEX_UNIT_DIP, 12.5f);
        btn.setSingleLine(true);
        btn.setTypeface(null, android.graphics.Typeface.NORMAL);
        int iconPx = Math.round(14 * density);
        ToolbarIconDrawable icon = new ToolbarIconDrawable(iconType, iconPx, sysTextColor);
        icon.setBounds(0, 0, iconPx, iconPx);
        btn.setCompoundDrawables(icon, null, null, null);
        btn.setCompoundDrawablePadding(Math.round(3.5f * density));
        applyCategoryBtnBackground(btn, false);
        btn.setFocusable(false);
        btn.setClickable(true);
        int padH = Math.round(7.5f * density);
        btn.setPadding(padH, 0, padH, 0);
        btn.setLayoutParams(new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.MATCH_PARENT));
        btn.setOnClickListener(v -> showCategoryPopup(categoryIndex, v));
        return btn;
    }

    private View createIconToolbarButton(int iconType, String contentDesc, View.OnClickListener listener) {
        float density = getResources().getDisplayMetrics().density;
        android.widget.ImageView btn = new android.widget.ImageView(this);
        int iconPx = Math.round(16 * density);
        btn.setImageDrawable(new ToolbarIconDrawable(iconType, iconPx, sysTextColor));
        btn.setScaleType(android.widget.ImageView.ScaleType.CENTER);
        btn.setContentDescription(contentDesc);
        applyCategoryBtnBackground(btn, false);
        btn.setFocusable(false);
        btn.setClickable(true);
        int padH = Math.round(8.5f * density);
        btn.setPadding(padH, 0, padH, 0);
        btn.setLayoutParams(new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.MATCH_PARENT));
        btn.setOnClickListener(v -> {
            dismissCategoryPopup();
            if (listener != null) listener.onClick(v);
        });
        return btn;
    }

    private View createPaletteToolbarButton() {
        TextView button=new TextView(this);
        button.setText(">_"); button.setTextColor(sysTextColor); button.setTextSize(14);
        button.setGravity(Gravity.CENTER); button.setContentDescription(getString(R.string.palette_title));
        int padding=Math.round(10*getResources().getDisplayMetrics().density);
        button.setPadding(padding,0,padding,0); applyCategoryBtnBackground(button,false);
        button.setLayoutParams(new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,ViewGroup.LayoutParams.MATCH_PARENT));
        button.setOnClickListener(v -> showCommandPalette()); return button;
    }
    private void setupToolbarPopup() {
        float density = getResources().getDisplayMetrics().density;
        LinearLayout rootContainer = new LinearLayout(this);
        rootContainer.setOrientation(LinearLayout.VERTICAL);
        rootContainer.setBackgroundColor(Color.TRANSPARENT);

        mainToolbar = new FrameLayout(this);
        int outerPadH = Math.round(6 * density);
        int outerPadTop = Math.round(3 * density);
        int outerPadBottom = Math.round(5 * density);
        mainToolbar.setPadding(outerPadH, outerPadTop, outerPadH, outerPadBottom);
        mainToolbar.setClipToPadding(false);

        HorizontalScrollView scrollView = new HorizontalScrollView(this);
        scrollView.setTag("pillContainer");
        scrollView.setHorizontalScrollBarEnabled(false);
        scrollView.setOverScrollMode(View.OVER_SCROLL_NEVER);
        GradientDrawable pillBg = new GradientDrawable();
        pillBg.setColor(getToolbarPillBgColor());
        pillBg.setCornerRadius(12 * density);
        pillBg.setStroke(Math.max(1, Math.round(0.6f * density)), getToolbarBorderColor());
        scrollView.setBackground(pillBg);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.LOLLIPOP) {
            scrollView.setElevation(5 * density);
            scrollView.setClipToOutline(true);
        }

        int pillHeightPx = Math.round(38 * density);
        LinearLayout buttonStack = new LinearLayout(this);
        buttonStack.setOrientation(LinearLayout.HORIZONTAL);
        buttonStack.setGravity(Gravity.CENTER_VERTICAL);
        buttonStack.setLayoutParams(new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, pillHeightPx));

        View[] barItems = new View[] {
            createPaletteToolbarButton(),
            createCategoryToolbarButton(getStringResourceByName("toolbar_cat_file"), ToolbarIconDrawable.ICON_FILE, 0),
            createCategoryToolbarButton(getStringResourceByName("toolbar_cat_edit"), ToolbarIconDrawable.ICON_EDIT, 1),
            createCategoryToolbarButton(getStringResourceByName("toolbar_find"), ToolbarIconDrawable.ICON_FIND, 2),
            createCategoryToolbarButton(getStringResourceByName("toolbar_cat_view"), ToolbarIconDrawable.ICON_VIEW, 3),
            createIconToolbarButton(ToolbarIconDrawable.ICON_UNDO, getStringResourceByName("toolbar_undo"), v -> cmdUndo()),
            createIconToolbarButton(ToolbarIconDrawable.ICON_REDO, getStringResourceByName("toolbar_redo"), v -> cmdRedo()),
            createIconToolbarButton(ToolbarIconDrawable.ICON_TAB, getStringResourceByName("menu_tab"), v -> cmdIndentLines(false))
        };
        for (int i = 0; i < barItems.length; i++) {
            if (i > 0) {
                buttonStack.addView(createPillSeparator());
            }
            buttonStack.addView(barItems[i]);
        }

        scrollView.addView(buttonStack);
        FrameLayout.LayoutParams pillParams = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, pillHeightPx, Gravity.CENTER_HORIZONTAL);
        mainToolbar.addView(scrollView, pillParams);

        searchContainer = new LinearLayout(this);
        searchContainer.setTag("searchContainer");
        searchContainer.setOrientation(LinearLayout.VERTICAL);
        searchContainer.setBackgroundColor((sysGutterBgColor & 0x00FFFFFF) | 0xF2000000);
        searchContainer.setVisibility(View.GONE);

        View borderLine = new View(this);
        borderLine.setTag("borderLine");
        int borderColor = (sysGutterTextColor & 0x00FFFFFF) | 0x40000000;
        borderLine.setBackgroundColor(borderColor);
        borderLine.setLayoutParams(new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 1));
        searchContainer.addView(borderLine);

        searchToolbar = new LinearLayout(this);
        searchToolbar.setOrientation(LinearLayout.HORIZONTAL);
        searchToolbar.setGravity(Gravity.CENTER_VERTICAL);
        searchToolbar.setVisibility(View.GONE);
        searchField = new SearchEditText(this);
        searchField.setHint(getStringResourceByName("search_hint"));
        searchField.setLayoutParams(new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));
        searchField.setSingleLine(true);
        setEditTextStyle(searchField);
        searchField.setImeOptions(EditorInfo.IME_ACTION_SEARCH);
        searchField.addTextChangedListener(new TextWatcher() {
            @Override public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
            @Override public void onTextChanged(CharSequence s, int start, int before, int count) {}
            @Override public void afterTextChanged(Editable s) { updateSearchOptionsToCpp(); }
        });
        searchField.setOnEditorActionListener((v, actionId, event) -> {
            if (actionId == EditorInfo.IME_ACTION_SEARCH || (event != null && event.getKeyCode() == KeyEvent.KEYCODE_ENTER)) {
                actionFind(true);
                return true;
            }
            return false;
        });
        searchToolbar.addView(searchField);
        searchToolbar.addView(createToolbarButton("<", v -> actionFind(false)));
        searchToolbar.addView(createToolbarButton(">", v -> actionFind(true)));
        replaceToolbar = new LinearLayout(this);
        replaceToolbar.setOrientation(LinearLayout.HORIZONTAL);
        replaceToolbar.setGravity(Gravity.CENTER_VERTICAL);
        replaceToolbar.setVisibility(View.GONE);
        replaceField = new SearchEditText(this);
        replaceField.setHint(getStringResourceByName("replace_hint"));
        replaceField.setLayoutParams(new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f));
        replaceField.setSingleLine(true);
        setEditTextStyle(replaceField);
        replaceToolbar.addView(replaceField);
        replaceToolbar.addView(createToolbarButton(getStringResourceByName("replace_btn"), v -> actionReplaceNext()));
        replaceToolbar.addView(createToolbarButton(getStringResourceByName("replace_all_btn"), v -> actionReplaceAll()));
        LinearLayout optionsToolbar = new LinearLayout(this);
        optionsToolbar.setOrientation(LinearLayout.HORIZONTAL);
        TextView matchCaseBtn = createToolbarButton("Aa", v -> {
            searchMatchCase = !searchMatchCase;
            v.setAlpha(searchMatchCase ? 1.0f : 0.4f);
            updateSearchOptionsToCpp();
        });
        matchCaseBtn.setAlpha(0.4f);
        TextView wholeWordBtn = createToolbarButton("\\b", v -> {
            searchWholeWord = !searchWholeWord;
            v.setAlpha(searchWholeWord ? 1.0f : 0.4f);
            updateSearchOptionsToCpp();
        });
        wholeWordBtn.setAlpha(0.4f);
        TextView regexBtn = createToolbarButton(".*", v -> {
            searchRegex = !searchRegex;
            v.setAlpha(searchRegex ? 1.0f : 0.4f);
            updateSearchOptionsToCpp();
        });
        regexBtn.setAlpha(0.4f);
        optionsToolbar.addView(matchCaseBtn);
        optionsToolbar.addView(wholeWordBtn);
        optionsToolbar.addView(regexBtn);
        searchToolbar.addView(optionsToolbar);
        searchToolbar.addView(createToolbarButton(getStringResourceByName("toolbar_done"), v -> resetToolbarToMain()));
        int padH = (int) (12 * density);
        int padV = (int) (8 * density);
        searchToolbar.setPadding(padH, padV, padH, padV);
        replaceToolbar.setPadding(padH, 0, padH, padV);
        searchContainer.addView(searchToolbar);
        searchContainer.addView(replaceToolbar);

        rootContainer.addView(mainToolbar, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        rootContainer.addView(searchContainer, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        rootContainer.addOnLayoutChangeListener((v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> {
            int newH = bottom - top;
            int oldH = oldBottom - oldTop;
            if (newH != oldH && isKeyboardOpen && newH > 0) {
                currentEffectiveBottomInset = lastKeyboardHeight + newH;
                updateVisibleHeight(currentEffectiveBottomInset);
                updatePreviewLayout();
            }
        });
        toolbarPopup = new PopupWindow(rootContainer, ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        toolbarPopup.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        toolbarPopup.setOutsideTouchable(false);
        toolbarPopup.setFocusable(false);
        toolbarPopup.setInputMethodMode(PopupWindow.INPUT_METHOD_NOT_NEEDED);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            toolbarPopup.setTouchModal(false);
            toolbarPopup.setIsClippedToScreen(true);
        }
        View.OnFocusChangeListener focusListener = (v, hasFocus) -> {
            if (v instanceof AppCompatEditText) {
                GradientDrawable bg = (GradientDrawable) v.getBackground();
                if (hasFocus) {
                    bg.setStroke((int)(2 * getResources().getDisplayMetrics().density), sysAccentColor);
                } else {
                    bg.setStroke(0, Color.TRANSPARENT);
                }
            } else if (v instanceof TextView) {
                if (hasFocus) {
                    GradientDrawable focusBg = new GradientDrawable();
                    focusBg.setColor((sysTextColor & 0x00FFFFFF) | 0x20000000);
                    focusBg.setCornerRadius(8 * getResources().getDisplayMetrics().density);
                    v.setBackground(focusBg);
                } else {
                    android.util.TypedValue outValue = new android.util.TypedValue();
                    getTheme().resolveAttribute(android.R.attr.selectableItemBackgroundBorderless, outValue, true);
                    v.setBackgroundResource(outValue.resourceId);
                }
            }
            if (!hasFocus) {
                mainHandler.postDelayed(() -> {
                    if (toolbarPopup != null && toolbarPopup.getContentView() != null) {
                        View focusedView = toolbarPopup.getContentView().findFocus();
                        if (focusedView == null && searchToolbar.getVisibility() == View.VISIBLE) {
                            resetToolbarToMain();
                        }
                    }
                }, 100);
            }
        };
        applyFocusListenerToAll(searchContainer, focusListener);
    }

    private void setEditTextStyle(AppCompatEditText editText) {
        GradientDrawable bg = new GradientDrawable();
        bg.setShape(GradientDrawable.RECTANGLE);
        bg.setCornerRadius(16 * getResources().getDisplayMetrics().density);
        int edBg = (sysBgColor & 0x00FFFFFF) | 0x80000000;
        bg.setColor(edBg);
        int padH = (int) (12 * getResources().getDisplayMetrics().density);
        int padV = (int) (8 * getResources().getDisplayMetrics().density);
        editText.setPadding(padH, padV, padH, padV);
        editText.setBackground(bg);
        editText.setTextColor(sysTextColor);
        editText.setHintTextColor((sysTextColor & 0x00FFFFFF) | 0x80000000);
        editText.setBackgroundTintList(android.content.res.ColorStateList.valueOf(Color.TRANSPARENT));
    }

    private TextView createToolbarButton(String title, View.OnClickListener listener) {
        TextView btn = new TextView(this);
        btn.setTextColor(sysTextColor);
        btn.setText(title);
        btn.setOnClickListener(listener);
        btn.setGravity(Gravity.CENTER);
        btn.setTextSize(15.0f);
        android.util.TypedValue outValue = new android.util.TypedValue();
        getTheme().resolveAttribute(android.R.attr.selectableItemBackgroundBorderless, outValue, true);
        btn.setBackgroundResource(outValue.resourceId);
        btn.setFocusable(true);
        btn.setClickable(true);
        btn.setFocusableInTouchMode(false);
        int padH = (int) (16 * getResources().getDisplayMetrics().density);
        int padV = (int) (14 * getResources().getDisplayMetrics().density);
        btn.setPadding(padH, padV, padH, padV);
        btn.setOnKeyListener((v, keyCode, event) -> {
            if (event.getAction() == KeyEvent.ACTION_DOWN) {
                boolean isCtrl = event.isCtrlPressed() || event.isMetaPressed();
                if (isCtrl) {
                    if (keyCode == KeyEvent.KEYCODE_F) { openSearchUI(false); return true; }
                    if (keyCode == KeyEvent.KEYCODE_H || keyCode == KeyEvent.KEYCODE_R) { openSearchUI(true); return true; }
                }
                if (keyCode == KeyEvent.KEYCODE_ENTER || keyCode == KeyEvent.KEYCODE_SPACE || keyCode == KeyEvent.KEYCODE_NUMPAD_ENTER) {
                    v.performClick();
                    return true;
                }
            }
            return false;
        });
        return btn;
    }

    private void showToolbarPopup(int keyboardHeight) {
        if (toolbarPopup != null && rootView != null && rootView.getWindowToken() != null) {
            updateToolbarToggleStates();
            toolbarPopup.showAtLocation(rootView, Gravity.BOTTOM | Gravity.LEFT, 0, keyboardHeight);
        }
    }

    private void updateToolbarPopupPosition(int keyboardHeight) {
        if (toolbarPopup != null && toolbarPopup.isShowing()) toolbarPopup.update(0, keyboardHeight, -1, -1);
    }

    private void openSearchUI(boolean withReplace) {
        dismissCategoryPopup();
        boolean wasAlreadyOpen = searchToolbar != null && searchToolbar.getVisibility() == View.VISIBLE;
        isSwitchingUI = true;
        mainToolbar.setVisibility(View.GONE);
        if (searchContainer != null) searchContainer.setVisibility(View.VISIBLE);
        searchToolbar.setVisibility(View.VISIBLE);
        replaceToolbar.setVisibility(withReplace ? View.VISIBLE : View.GONE);
        if (!wasAlreadyOpen) {
            String autoText = cmdGetAutoSearchText();
            if (autoText != null) searchField.setText(autoText);
            searchField.selectAll();
        }
        if (toolbarPopup != null && !toolbarPopup.isShowing()) {
            showToolbarPopup(lastKeyboardHeight);
            isKeyboardOpen = true;
        }
        toolbarPopup.setFocusable(true);
        toolbarPopup.setInputMethodMode(PopupWindow.INPUT_METHOD_NEEDED);
        toolbarPopup.update();
        Runnable requestFocusTask = new Runnable() {
            int retry = 5;
            @Override public void run() {
                if(commandPaletteOverlay!=null) return;
                AppCompatEditText targetField = (wasAlreadyOpen && withReplace) ? replaceField : searchField;
                targetField.requestFocus();
                InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
                boolean success = false;
                if (imm != null) success = imm.showSoftInput(targetField, 0);
                if (!success && retry > 0) {
                    retry--;
                    targetField.postDelayed(this, 20);
                } else mainHandler.postDelayed(() -> isSwitchingUI = false, 300);
            }
        };
        searchField.post(requestFocusTask);
    }

    public void resetToolbarToMain() {
        isSwitchingUI = true;
        resetToolbarToMainInternal();
        if (isHardwareKeyboardConnected() && !isToolbarRequestedByTap) {
            if (toolbarPopup != null && toolbarPopup.isShowing()) {
                toolbarPopup.dismiss();
            }
            isKeyboardOpen = false;
        } else {
            if (toolbarPopup != null) {
                toolbarPopup.setFocusable(false);
                toolbarPopup.setInputMethodMode(PopupWindow.INPUT_METHOD_NOT_NEEDED);
                toolbarPopup.update();
            }
        }
        Runnable requestFocusTask = new Runnable() {
            int retry = 5;
            @Override public void run() {
                if(commandPaletteOverlay!=null) { isSwitchingUI=false; return; }
                imeView.requestFocus();
                if (!isHardwareKeyboardConnected()) {
                    InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
                    boolean success = false;
                    if (imm != null) success = imm.showSoftInput(imeView, 0);
                    if (!success && retry > 0) {
                        retry--;
                        imeView.postDelayed(this, 20);
                        return;
                    }
                }
                mainHandler.postDelayed(() -> isSwitchingUI = false, 300);
            }
        };
        imeView.post(requestFocusTask);
        if (rootView != null && Build.VERSION.SDK_INT >= Build.VERSION_CODES.KITKAT) {
            rootView.requestApplyInsets();
        }
    }

    private void resetToolbarToMainInternal() {
        dismissCategoryPopup();
        mainToolbar.setVisibility(View.VISIBLE);
        if (searchContainer != null) searchContainer.setVisibility(View.GONE);
        searchToolbar.setVisibility(View.GONE);
        replaceToolbar.setVisibility(View.GONE);
        updateToolbarToggleStates();
    }

    private void updateSearchOptionsToCpp() {
        String q = searchField.getText().toString();
        String r = replaceField.getText().toString();
        cmdSetSearchOptions(q, r, searchMatchCase, searchWholeWord, searchRegex);
    }

    private void actionFind(boolean forward) {
        updateSearchOptionsToCpp();
        cmdFindNext(forward);
    }

    private void actionReplaceNext() {
        updateSearchOptionsToCpp();
        cmdReplaceNext();
    }

    private void actionReplaceAll() {
        updateSearchOptionsToCpp();
        int count = cmdReplaceAll();
        String fmt = getStringResourceByName("replace_all_result");
        String msg;
        try {
            msg = String.format(fmt, count);
        } catch (Exception e) {
            msg = count + " occurrence(s) replaced.";
        }
        Toast.makeText(this, msg, Toast.LENGTH_SHORT).show();
    }

    private void actionCut() {
        String text = cmdCopy();
        if (text != null && !text.isEmpty()) {
            if (!setClipboardText(text)) return;
        }
        cmdDeleteForCut();
    }

    private void actionCopy() {
        String text = cmdCopy();
        if (text != null && !text.isEmpty()) setClipboardText(text);
    }

    private void actionPaste() {
        String text = getClipboardText();
        if (text != null && !text.isEmpty()) cmdPaste(text);
    }

    private boolean setClipboardText(String text) {
        if (text == null) return false;
        sInternalClipboardFallback = text;
        boolean copiedToSystem = false;
        android.content.ClipboardManager clipboard = (android.content.ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
        if (clipboard != null && text.length() <= 262144) {
            try {
                android.content.ClipData clip = android.content.ClipData.newPlainText("miu", text);
                clipboard.setPrimaryClip(clip);
                copiedToSystem = true;
            } catch (RuntimeException ignored) {
                copiedToSystem = false;
            }
        }
        if (copiedToSystem) {
            sInternalClipboardOversize = false;
            sInternalClipboardTimestamp = 0L;
        } else {
            sInternalClipboardOversize = true;
            long sysTs = 0L;
            if (clipboard != null) {
                try {
                    android.content.ClipDescription desc = clipboard.getPrimaryClipDescription();
                    if (desc != null && Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                        sysTs = desc.getTimestamp();
                    }
                } catch (RuntimeException ignored) {}
            }
            sInternalClipboardTimestamp = sysTs;
        }
        Toast.makeText(this, getStringResourceByName("msg_copied"), Toast.LENGTH_SHORT).show();
        return true;
    }

    private String getClipboardText() {
        android.content.ClipboardManager clipboard = (android.content.ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
        android.content.ClipData clip = null;
        if (clipboard != null) {
            try {
                clip = clipboard.getPrimaryClip();
            } catch (RuntimeException ignored) {
                clip = null;
            }
        }
        if (sInternalClipboardFallback != null && sInternalClipboardOversize) {
            boolean externalNewer = false;
            if (clip != null && clip.getItemCount() > 0 && Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                android.content.ClipDescription desc = clip.getDescription();
                if (desc != null && sInternalClipboardTimestamp > 0L && desc.getTimestamp() > sInternalClipboardTimestamp) {
                    CharSequence label = desc.getLabel();
                    if (label == null || !"miu".contentEquals(label)) {
                        externalNewer = true;
                    }
                }
            }
            if (!externalNewer) {
                return sInternalClipboardFallback;
            }
            sInternalClipboardOversize = false;
        }
        if (clip != null && clip.getItemCount() > 0) {
            android.content.ClipData.Item item = clip.getItemAt(0);
            if (item != null) {
                CharSequence text = item.getText();
                if (text != null) return text.toString();
            }
        }
        return sInternalClipboardFallback;
    }

    private void showTrackedDialog(AlertDialog dialog) {
        showTrackedDialog(dialog, null);
    }

    private void showTrackedDialog(AlertDialog dialog, Runnable onDismissExtra) {
        if (dialog == null || isFinishing() || isDestroyed()) {
            if (onDismissExtra != null) onDismissExtra.run();
            return;
        }
        if (activeAlertDialog != null && activeAlertDialog.isShowing()) {
            try {
                activeAlertDialog.dismiss();
            } catch (Exception ignored) {}
        }
        activeAlertDialog = dialog;
        dialog.setOnDismissListener(d -> {
            if (activeAlertDialog == dialog) {
                activeAlertDialog = null;
            }
            if (onDismissExtra != null) {
                onDismissExtra.run();
            }
        });
        dialog.show();
    }

    private void dismissLoadingDialog() {
        if (activeLoadingDialog != null) {
            if (activeLoadingDialog.isShowing()) {
                try {
                    activeLoadingDialog.dismiss();
                } catch (Exception ignored) {}
            }
            activeLoadingDialog = null;
        }
    }

    private void actionGoTo() {
        AppCompatEditText input = new AppCompatEditText(this);
        input.setInputType(InputType.TYPE_CLASS_NUMBER);
        input.setImeOptions(EditorInfo.IME_ACTION_DONE);
        input.setTextColor(sysTextColor);
        input.setHintTextColor((sysTextColor & 0x00FFFFFF) | 0x80000000);
        input.setBackgroundTintList(android.content.res.ColorStateList.valueOf(sysAccentColor));
        int currentLine = cmdGetCurrentLine();
        input.setText(String.valueOf(currentLine));
        input.selectAll();
        boolean isDark = isDarkThemeActive();
        int dialogTheme = isDark ? android.R.style.Theme_DeviceDefault_Dialog_Alert : android.R.style.Theme_DeviceDefault_Light_Dialog_Alert;
        AlertDialog dialog = new AlertDialog.Builder(this, dialogTheme)
                .setTitle(getStringResourceByName("dialog_goto_title"))
                .setView(input)
                .setPositiveButton(getStringResourceByName("dialog_goto_btn"), (d, which) -> {
                    try {
                        int line = Integer.parseInt(input.getText().toString());
                        cmdGoToLine(line);
                    } catch (NumberFormatException e) {}
                })
                .setNegativeButton(getStringResourceByName("toolbar_cancel"), null)
                .create();
        input.setOnEditorActionListener((v, actionId, event) -> {
            if (actionId == EditorInfo.IME_ACTION_DONE || (event != null && event.getKeyCode() == KeyEvent.KEYCODE_ENTER && event.getAction() == KeyEvent.ACTION_DOWN)) {
                try {
                    int line = Integer.parseInt(input.getText().toString());
                    cmdGoToLine(line);
                } catch (NumberFormatException e) {}
                dialog.dismiss();
                return true;
            }
            return false;
        });
        dialog.setOnShowListener(d -> {
            android.widget.Button posBtn = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
            if (posBtn != null) posBtn.setTextColor(sysAccentColor);
            android.widget.Button negBtn = dialog.getButton(AlertDialog.BUTTON_NEGATIVE);
            if (negBtn != null) negBtn.setTextColor(sysAccentColor);
            input.requestFocus();
            input.postDelayed(() -> {
                InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
                if (imm != null) imm.showSoftInput(input, InputMethodManager.SHOW_IMPLICIT);
            }, 100);
        });
        showTrackedDialog(dialog);
    }

    private void confirmSaveIfNeeded(Runnable nextAction) {
        if (!cmdIsDirty()) {
            nextAction.run();
            return;
        }
        boolean isDark = isDarkThemeActive();
        int dialogTheme = isDark ? android.R.style.Theme_DeviceDefault_Dialog_Alert : android.R.style.Theme_DeviceDefault_Light_Dialog_Alert;
        AlertDialog dialog = new AlertDialog.Builder(this, dialogTheme)
                .setTitle(getStringResourceByName("dialog_unsaved_title"))
                .setMessage(getStringResourceByName("dialog_unsaved_msg"))
                .setPositiveButton(getStringResourceByName("dialog_btn_save"), (d, which) -> actionSaveDocument(nextAction))
                .setNegativeButton(getStringResourceByName("dialog_btn_dont_save"), (d, which) -> nextAction.run())
                .setNeutralButton(getStringResourceByName("toolbar_cancel"), null)
                .create();
        dialog.setOnShowListener(d -> {
            android.widget.Button posBtn = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
            if (posBtn != null) posBtn.setTextColor(sysAccentColor);
            android.widget.Button negBtn = dialog.getButton(AlertDialog.BUTTON_NEGATIVE);
            if (negBtn != null) negBtn.setTextColor(sysAccentColor);
            android.widget.Button neuBtn = dialog.getButton(AlertDialog.BUTTON_NEUTRAL);
            if (neuBtn != null) neuBtn.setTextColor(sysAccentColor);
        });
        showTrackedDialog(dialog);
    }

    private void actionNewDocument() {
        confirmSaveIfNeeded(() -> {
            openTaskGeneration.incrementAndGet();
            isOpeningDocument = false;
            dismissLoadingDialog();
            saveCurrentViewState();
            mainHandler.removeCallbacks(debouncedPreviewUpdateRunnable);
            cmdNewDocument();
            if (activeTempOpenFile != null) {
                //noinspection ResultOfMethodCallIgnored
                activeTempOpenFile.delete();
                activeTempOpenFile = null;
            }
            currentDocumentUri = null;
            lastKnownModifiedTime = 0L;
            previewShellLoaded = false;
            pendingPreviewShellIsMdOrMermaid = false;
            pendingPreviewDomRefresh = false;
            if (isLivePreviewVisible) updateLivePreviewContent(true);
            showSoftwareKeyboardIfNeeded();
            Toast.makeText(this, getStringResourceByName("msg_new_doc"), Toast.LENGTH_SHORT).show();
        });
    }

    private void actionOpenDocument() {
        confirmSaveIfNeeded(() -> {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            startActivityForResult(intent, REQUEST_CODE_OPEN_DOCUMENT);
        });
    }

    private List<Uri> getRecentUris() {
        SharedPreferences prefs = getSharedPreferences(PREFS_NAME, MODE_PRIVATE);
        String raw = prefs.getString(KEY_RECENT_URIS, "");
        List<Uri> list = new ArrayList<>();
        boolean pruned = false;
        if (raw != null && !raw.isEmpty()) {
            String[] parts = raw.split("\n");
            for (String p : parts) {
                String trimmed = p.trim();
                if (!trimmed.isEmpty()) {
                    try {
                        Uri parsed = Uri.parse(trimmed);
                        if (canAddUriToRecents(parsed)) {
                            list.add(parsed);
                        } else {
                            pruned = true;
                        }
                    } catch (Exception ignored) {
                        pruned = true;
                    }
                }
            }
        }
        if (pruned) {
            if (list.isEmpty()) {
                prefs.edit().remove(KEY_RECENT_URIS).apply();
            } else {
                StringBuilder sb = new StringBuilder();
                for (int i = 0; i < list.size(); i++) {
                    if (i > 0) sb.append("\n");
                    sb.append(list.get(i).toString());
                }
                prefs.edit().putString(KEY_RECENT_URIS, sb.toString()).apply();
            }
        }
        return list;
    }

    private boolean takePersistablePermissionSafely(Uri uri, int intentFlags) {
        if (uri == null || !"content".equalsIgnoreCase(uri.getScheme())) return false;
        int persistFlags = intentFlags & (Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        if ((persistFlags & Intent.FLAG_GRANT_WRITE_URI_PERMISSION) == 0) {
            try {
                getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
                sessionPersistedUris.add(uri.toString());
                return true;
            } catch (SecurityException ignored) {
                return false;
            }
        }
        try {
            getContentResolver().takePersistableUriPermission(uri, persistFlags);
            sessionPersistedUris.add(uri.toString());
            return true;
        } catch (SecurityException e) {
            try {
                getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
                sessionPersistedUris.add(uri.toString());
                return true;
            } catch (SecurityException ignored) {
                return false;
            }
        }
    }

    private boolean hasPersistedReadPermission(Uri uri) {
        if (uri == null || !"content".equalsIgnoreCase(uri.getScheme())) return false;
        if (sessionPersistedUris.contains(uri.toString())) return true;
        try {
            List<UriPermission> perms = getContentResolver().getPersistedUriPermissions();
            if (perms != null) {
                for (UriPermission perm : perms) {
                    if (perm != null && uri.equals(perm.getUri()) && (perm.isReadPermission() || perm.isWritePermission())) {
                        return true;
                    }
                }
            }
        } catch (Exception ignored) {}
        return false;
    }

    private boolean canAddUriToRecents(Uri uri) {
        if (uri == null) return false;
        String scheme = uri.getScheme();
        if ("content".equalsIgnoreCase(scheme)) {
            return hasPersistedReadPermission(uri);
        }
        if ("file".equalsIgnoreCase(scheme)) {
            if (isDisallowedFileUri(uri)) return false;
            String path = uri.getPath();
            if (path == null || path.isEmpty()) return false;
            try {
                File f = new File(path).getCanonicalFile();
                return f.exists() && f.isFile() && f.canRead();
            } catch (Exception ignored) {
                return false;
            }
        }
        return false;
    }

    private void addRecentUri(Uri uri) {
        if (uri == null || !canAddUriToRecents(uri)) return;
        List<Uri> list = getRecentUris();
        String target = uri.toString();
        for (int i = list.size() - 1; i >= 0; i--) {
            if (list.get(i).toString().equals(target)) {
                list.remove(i);
            }
        }
        list.add(0, uri);
        while (list.size() > MAX_RECENT_FILES) {
            list.remove(list.size() - 1);
        }
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < list.size(); i++) {
            if (i > 0) sb.append("\n");
            sb.append(list.get(i).toString());
        }
        getSharedPreferences(PREFS_NAME, MODE_PRIVATE).edit().putString(KEY_RECENT_URIS, sb.toString()).apply();
    }

    private void clearRecentUris() {
        getSharedPreferences(PREFS_NAME, MODE_PRIVATE).edit().remove(KEY_RECENT_URIS).apply();
    }

    private void actionOpenRecent() {
        List<Uri> recents = getRecentUris();
        boolean isDark = isDarkThemeActive();
        int dialogTheme = isDark ? android.R.style.Theme_DeviceDefault_Dialog_Alert : android.R.style.Theme_DeviceDefault_Light_Dialog_Alert;
        if (recents.isEmpty()) {
            Toast.makeText(this, getStringResourceByName("menu_no_recent"), Toast.LENGTH_SHORT).show();
            return;
        }
        String[] labels = new String[recents.size()];
        for (int i = 0; i < recents.size(); i++) {
            labels[i] = getFileName(recents.get(i));
        }
        AlertDialog dialog = new AlertDialog.Builder(this, dialogTheme)
                .setTitle(getStringResourceByName("menu_open_recent"))
                .setItems(labels, (d, which) -> {
                    if (which >= 0 && which < recents.size()) {
                        Uri selected = recents.get(which);
                        confirmSaveIfNeeded(() -> loadDocumentFromUri(selected));
                    }
                })
                .setNeutralButton(getStringResourceByName("menu_clear_recent"), (d, which) -> clearRecentUris())
                .setNegativeButton(getStringResourceByName("toolbar_cancel"), null)
                .create();
        dialog.setOnShowListener(d -> {
            android.widget.Button negBtn = dialog.getButton(AlertDialog.BUTTON_NEGATIVE);
            if (negBtn != null) negBtn.setTextColor(sysAccentColor);
            android.widget.Button neuBtn = dialog.getButton(AlertDialog.BUTTON_NEUTRAL);
            if (neuBtn != null) neuBtn.setTextColor(sysAccentColor);
        });
        showTrackedDialog(dialog);
    }

    private String getViewStateKey(Uri uri) {
        return uri != null ? "vs_" + uri.toString() : "vs___untitled__";
    }

    private void saveCurrentViewState() {
        double[] state = cmdGetViewState();
        if (state == null || state.length < 5) return;
        String key = getViewStateKey(currentDocumentUri);
        long head = Math.max(0L, Math.round(state[2]));
        long anchor = Math.max(0L, Math.round(state[3]));
        String val = ((float) state[0]) + "," + ((float) state[1]) + "," + head + "," + anchor + "," + (state[4] > 0.5 ? "1" : "0");
        getSharedPreferences(PREFS_NAME, MODE_PRIVATE).edit().putString(key, val).apply();
    }

    private void restoreViewStateForUri(Uri uri) {
        String key = getViewStateKey(uri);
        String val = getSharedPreferences(PREFS_NAME, MODE_PRIVATE).getString(key, null);
        if (val == null || val.isEmpty()) return;
        try {
            String[] parts = val.split(",");
            if (parts.length >= 5) {
                float sx = Float.parseFloat(parts[0]);
                float sy = Float.parseFloat(parts[1]);
                long head = Long.parseLong(parts[2]);
                long anchor = Long.parseLong(parts[3]);
                boolean ww = "1".equals(parts[4]);
                cmdSetViewState(sx, sy, head, anchor, ww);
                updateToolbarToggleStates();
            }
        } catch (Exception ignored) {}
    }

    private long queryLastModified(Uri uri) {
        if (uri == null) return 0L;
        if ("content".equals(uri.getScheme())) {
            try (android.database.Cursor cursor = getContentResolver().query(uri, new String[]{DocumentsContract.Document.COLUMN_LAST_MODIFIED}, null, null, null)) {
                if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0)) {
                    return cursor.getLong(0);
                }
            } catch (Exception ignored) {}
        } else if ("file".equals(uri.getScheme()) && uri.getPath() != null) {
            File f = new File(uri.getPath());
            if (f.exists()) return f.lastModified();
        }
        return 0L;
    }

    private void checkExternalDocumentModification() {
        if (currentDocumentUri == null || lastKnownModifiedTime <= 0L || isShowingReloadPrompt || isOpeningDocument) return;
        long currentMod = queryLastModified(currentDocumentUri);
        if (currentMod > lastKnownModifiedTime) {
            if (!cmdIsDirty()) {
                loadDocumentFromUri(currentDocumentUri);
            } else {
                isShowingReloadPrompt = true;
                boolean isDark = isDarkThemeActive();
                int dialogTheme = isDark ? android.R.style.Theme_DeviceDefault_Dialog_Alert : android.R.style.Theme_DeviceDefault_Light_Dialog_Alert;
                String keepMineLabel = "ja".equals(Locale.getDefault().getLanguage()) ? "自分の変更を維持" : "Keep Mine";
                AlertDialog dialog = new AlertDialog.Builder(this, dialogTheme)
                        .setMessage(getStringResourceByName("reload_prompt"))
                        .setPositiveButton(android.R.string.ok, (d, which) -> {
                            lastKnownModifiedTime = currentMod;
                            isShowingReloadPrompt = false;
                            loadDocumentFromUri(currentDocumentUri);
                        })
                        .setNeutralButton(keepMineLabel, (d, which) -> {
                            lastKnownModifiedTime = currentMod;
                            isShowingReloadPrompt = false;
                        })
                        .setNegativeButton(getStringResourceByName("toolbar_cancel"), (d, which) -> isShowingReloadPrompt = false)
                        .create();
                dialog.setOnShowListener(d -> {
                    android.widget.Button posBtn = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
                    if (posBtn != null) posBtn.setTextColor(sysAccentColor);
                    android.widget.Button negBtn = dialog.getButton(AlertDialog.BUTTON_NEGATIVE);
                    if (negBtn != null) negBtn.setTextColor(sysAccentColor);
                    android.widget.Button neuBtn = dialog.getButton(AlertDialog.BUTTON_NEUTRAL);
                    if (neuBtn != null) neuBtn.setTextColor(sysAccentColor);
                });
                showTrackedDialog(dialog, () -> isShowingReloadPrompt = false);
            }
        }
    }

    private void actionSaveDocument(Runnable onSuccess) {
        if (currentDocumentUri == null) actionSaveAsDocument(onSuccess);
        else saveToUri(currentDocumentUri, onSuccess);
    }

    private void actionSaveAsDocument(Runnable onSuccess) {
        this.pendingAction = onSuccess;
        Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        String defaultTitle = (currentDocumentUri != null) ? getFileName(currentDocumentUri) : (getStringResourceByName("untitled") + ".txt");
        intent.putExtra(Intent.EXTRA_TITLE, defaultTitle);
        startActivityForResult(intent, REQUEST_CODE_SAVE_DOCUMENT);
    }

    private void verifyOpenedFdSafe(Uri uri, ParcelFileDescriptor pfd) throws IOException {
        if (pfd == null) return;
        String resolved = null;
        try {
            resolved = Os.readlink("/proc/self/fd/" + pfd.getFd());
        } catch (Exception ignored) {}
        if (resolved == null || !resolved.startsWith("/")) return;
        boolean checkAllAppDataTrees = (uri == null || "file".equalsIgnoreCase(uri.getScheme()) || uri.getScheme() == null);
        if (isDisallowedResolvedPath(resolved, checkAllAppDataTrees)) {
            throw new SecurityException("Disallowed target file path.");
        }
    }

    private static void writeAllChunks(OutputStream os, byte[] data) throws IOException {
        int offset = 0;
        final int chunkSize = 65536;
        while (offset < data.length) {
            int len = Math.min(chunkSize, data.length - offset);
            os.write(data, offset, len);
            offset += len;
        }
    }

    private void writeBytesToUriSafely(Uri uri, byte[] data) throws IOException {
        if (uri == null || data == null) {
            throw new IOException("Invalid write arguments.");
        }
        if (isDisallowedFileUri(uri)) {
            throw new SecurityException("Disallowed file URI.");
        }
        final String[] modes = new String[]{"wt", "rwt", "w"};
        Exception lastOpenError = null;
        ParcelFileDescriptor pfd = null;
        for (String mode : modes) {
            try {
                pfd = getContentResolver().openFileDescriptor(uri, mode);
                if (pfd != null) {
                    break;
                }
            } catch (SecurityException | IllegalArgumentException | UnsupportedOperationException | FileNotFoundException e) {
                lastOpenError = e;
            }
        }
        if (pfd != null) {
            try (ParcelFileDescriptor pfdClose = pfd;
                 FileOutputStream fos = new ParcelFileDescriptor.AutoCloseOutputStream(pfdClose)) {
                verifyOpenedFdSafe(uri, pfdClose);
                writeAllChunks(fos, data);
                fos.flush();
                try {
                    FileChannel channel = fos.getChannel();
                    if (channel != null) {
                        channel.truncate(data.length);
                    }
                } catch (Exception ignored) {}
                try {
                    pfdClose.getFileDescriptor().sync();
                } catch (Exception ignored) {}
                return;
            }
        }

        OutputStream os = null;
        for (String mode : modes) {
            try {
                os = getContentResolver().openOutputStream(uri, mode);
                if (os != null) {
                    break;
                }
            } catch (SecurityException | IllegalArgumentException | UnsupportedOperationException | FileNotFoundException e) {
                lastOpenError = e;
            }
        }
        if (os == null) {
            try {
                os = getContentResolver().openOutputStream(uri);
            } catch (Exception e) {
                lastOpenError = e;
            }
        }
        if (os == null) {
            if (lastOpenError instanceof SecurityException) throw (SecurityException) lastOpenError;
            if (lastOpenError instanceof IOException) throw (IOException) lastOpenError;
            throw new IOException("Failed to open output stream for writing.", lastOpenError);
        }
        try (OutputStream out = os) {
            writeAllChunks(out, data);
            out.flush();
            if (out instanceof FileOutputStream) {
                FileOutputStream fos = (FileOutputStream) out;
                try {
                    FileChannel channel = fos.getChannel();
                    if (channel != null) {
                        channel.truncate(data.length);
                    }
                } catch (Exception ignored) {}
                try {
                    fos.getFD().sync();
                } catch (Exception ignored) {}
            }
        }
    }

    private void promptSaveAsUtf8Instead(Uri uri, Runnable onSuccess) {
        boolean isDark = isDarkThemeActive();
        int dialogTheme = isDark ? android.R.style.Theme_DeviceDefault_Dialog_Alert : android.R.style.Theme_DeviceDefault_Light_Dialog_Alert;
        String msg = "ja".equals(Locale.getDefault().getLanguage())
                ? "現在の文字コードで表現できない文字が含まれています。UTF-8として保存しますか？"
                : "Characters cannot be represented in the current encoding. Save as UTF-8 instead?";
        AlertDialog dialog = new AlertDialog.Builder(this, dialogTheme)
                .setMessage(msg)
                .setPositiveButton(android.R.string.yes, (d, which) -> {
                    cmdSetEncodingUtf8();
                    saveToUri(uri, onSuccess);
                })
                .setNegativeButton(getStringResourceByName("toolbar_cancel"), null)
                .create();
        dialog.setOnShowListener(d -> {
            android.widget.Button posBtn = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
            if (posBtn != null) posBtn.setTextColor(sysAccentColor);
            android.widget.Button negBtn = dialog.getButton(AlertDialog.BUTTON_NEGATIVE);
            if (negBtn != null) negBtn.setTextColor(sysAccentColor);
        });
        showTrackedDialog(dialog);
    }

    private void saveToUri(Uri uri, Runnable onSuccess) {
        if (uri == null || isDisallowedFileUri(uri)) {
            Toast.makeText(this, getStringResourceByName("msg_save_fail"), Toast.LENGTH_SHORT).show();
            return;
        }
        try {
            byte[] saveData = cmdGetSaveData();
            if (saveData != null) {
                writeBytesToUriSafely(uri, saveData);
                currentDocumentUri = uri;
                long queriedMod = queryLastModified(uri);
                lastKnownModifiedTime = queriedMod > 0L ? queriedMod : System.currentTimeMillis();
                addRecentUri(uri);
                cmdSetDisplayFileName(getFileName(uri));
                cmdMarkSaved();
                saveCurrentViewState();
                if (isLivePreviewVisible) updateLivePreviewContent(true);
                Toast.makeText(this, getStringResourceByName("msg_doc_saved"), Toast.LENGTH_SHORT).show();
                if (onSuccess != null) onSuccess.run();
            } else if (cmdWasLastSaveEncodingError()) {
                promptSaveAsUtf8Instead(uri, onSuccess);
            } else {
                Toast.makeText(this, getStringResourceByName("msg_encode_fail"), Toast.LENGTH_SHORT).show();
            }
        } catch (Exception e) {
            Toast.makeText(this, getStringResourceByName("msg_save_fail"), Toast.LENGTH_SHORT).show();
        }
    }

    @Override protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (resultCode == RESULT_OK && data != null && data.getData() != null) {
            Uri uri = data.getData();
            if (requestCode == REQUEST_CODE_EXPORT_PREVIEW_HTML) {
                byte[] bytes = pendingExportHtmlBytes;
                pendingExportHtmlBytes = null;
                if (bytes != null) {
                    try {
                        writeBytesToUriSafely(uri, bytes);
                        boolean ja = "ja".equals(Locale.getDefault().getLanguage());
                        Toast.makeText(this, ja ? "HTMLを書き出しました" : "Exported HTML", Toast.LENGTH_SHORT).show();
                    } catch (Exception e) {
                        Toast.makeText(this, getStringResourceByName("msg_save_fail"), Toast.LENGTH_SHORT).show();
                    }
                }
                return;
            }
            int flags = data.getFlags();
            if (requestCode == REQUEST_CODE_SAVE_DOCUMENT && flags == 0) {
                flags = Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
            }
            takePersistablePermissionSafely(uri, flags);
            if (requestCode == REQUEST_CODE_OPEN_DOCUMENT) loadDocumentFromUri(uri);
            else if (requestCode == REQUEST_CODE_SAVE_DOCUMENT) {
                saveToUri(uri, pendingAction);
                pendingAction = null;
            }
        } else {
            if (requestCode == REQUEST_CODE_SAVE_DOCUMENT) pendingAction = null;
            if (requestCode == REQUEST_CODE_EXPORT_PREVIEW_HTML) pendingExportHtmlBytes = null;
        }
    }

    private String getFileName(Uri uri) {
        String result = null;
        if ("content".equals(uri.getScheme())) {
            try (android.database.Cursor cursor = getContentResolver().query(uri, null, null, null, null)) {
                if (cursor != null && cursor.moveToFirst()) {
                    int idx = cursor.getColumnIndex(android.provider.OpenableColumns.DISPLAY_NAME);
                    if (idx >= 0) result = cursor.getString(idx);
                }
            } catch (Exception ignored) {}
        }
        if (result == null) {
            result = uri.getPath();
            if (result != null) {
                int cut = result.lastIndexOf('/');
                if (cut != -1) result = result.substring(cut + 1);
            }
        }
        return result != null ? result : "Unknown";
    }

    private static boolean isPathUnderDir(String candidatePath, String dirPath) {
        if (candidatePath == null || dirPath == null || dirPath.isEmpty()) return false;
        String normDir = dirPath.endsWith("/") && dirPath.length() > 1
                ? dirPath.substring(0, dirPath.length() - 1)
                : dirPath;
        if ("/".equals(normDir)) return true;
        return candidatePath.equals(normDir) || candidatePath.startsWith(normDir + "/");
    }

    private boolean isPathInsideDir(String path, File dir) {
        if (path == null || dir == null) return false;
        if (isPathUnderDir(path, dir.getAbsolutePath())) return true;
        try {
            if (isPathUnderDir(path, dir.getCanonicalPath())) return true;
        } catch (IOException ignored) {}
        return false;
    }

    private boolean isDisallowedResolvedPath(String path, boolean blockAllAppDataTrees) {
        if (path == null || path.isEmpty()) return true;
        if (isPathUnderDir(path, "/dev") ||
            isPathUnderDir(path, "/proc") ||
            isPathUnderDir(path, "/sys")) {
            return true;
        }
        if (blockAllAppDataTrees && (
            isPathUnderDir(path, "/data/data") ||
            isPathUnderDir(path, "/data/user") ||
            isPathUnderDir(path, "/data/user_de"))) {
            return true;
        }
        if (getApplicationInfo() != null && getApplicationInfo().dataDir != null) {
            if (isPathInsideDir(path, new File(getApplicationInfo().dataDir))) return true;
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
            if (isPathInsideDir(path, getDataDir())) return true;
        }
        File filesDir = getFilesDir();
        if (filesDir != null) {
            if (isPathInsideDir(path, filesDir)) return true;
            if (isPathInsideDir(path, filesDir.getParentFile())) return true;
        }
        if (isPathInsideDir(path, getCacheDir())) return true;
        return false;
    }

    private boolean isDisallowedFileUri(Uri uri) {
        if (uri == null) return true;
        String scheme = uri.getScheme();
        if (scheme != null && !"file".equalsIgnoreCase(scheme)) return false;
        String rawPath = uri.getPath();
        if (rawPath == null || rawPath.isEmpty()) return true;
        try {
            File rawFile = new File(rawPath);
            if (isDisallowedResolvedPath(rawFile.getAbsolutePath(), true)) return true;
            String canon = rawFile.getCanonicalPath();
            return isDisallowedResolvedPath(canon, true);
        } catch (IOException | SecurityException e) {
            return true;
        }
    }

    private long queryDeclaredStreamSize(Uri uri) {
        if (uri == null) return -1L;
        if ("content".equalsIgnoreCase(uri.getScheme())) {
            try (android.database.Cursor cursor = getContentResolver().query(uri, new String[]{OpenableColumns.SIZE}, null, null, null)) {
                if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0)) {
                    return cursor.getLong(0);
                }
            } catch (Exception ignored) {}
        } else if ("file".equalsIgnoreCase(uri.getScheme()) && uri.getPath() != null) {
            File f = new File(uri.getPath());
            if (f.exists() && f.isFile()) return f.length();
        }
        return -1L;
    }

    private void loadDocumentFromUri(Uri uri) {
        if (uri == null || isDisallowedFileUri(uri)) {
            Toast.makeText(this, getStringResourceByName("msg_open_fail"), Toast.LENGTH_SHORT).show();
            return;
        }
        saveCurrentViewState();
        File openCacheDir = new File(getCacheDir(), "open_cache");
        if (!openCacheDir.exists() && !openCacheDir.mkdirs()) {
            Toast.makeText(this, getStringResourceByName("msg_open_fail"), Toast.LENGTH_SHORT).show();
            return;
        }
        //noinspection ResultOfMethodCallIgnored
        openCacheDir.setReadable(false, false);
        //noinspection ResultOfMethodCallIgnored
        openCacheDir.setReadable(true, true);
        //noinspection ResultOfMethodCallIgnored
        openCacheDir.setWritable(false, false);
        //noinspection ResultOfMethodCallIgnored
        openCacheDir.setWritable(true, true);
        //noinspection ResultOfMethodCallIgnored
        openCacheDir.setExecutable(false, false);
        //noinspection ResultOfMethodCallIgnored
        openCacheDir.setExecutable(true, true);
        final long taskGen = openTaskGeneration.incrementAndGet();
        isOpeningDocument = true;
        dismissLoadingDialog();
        final File tempFile = new File(openCacheDir, "miu_open_" + UUID.randomUUID().toString() + ".tmp");

        final Runnable showProgressTask = () -> {
            if (openTaskGeneration.get() != taskGen || !isOpeningDocument || isFinishing() || isDestroyed()) return;
            boolean isDark = isDarkThemeActive();
            int dialogTheme = isDark ? android.R.style.Theme_DeviceDefault_Dialog_Alert : android.R.style.Theme_DeviceDefault_Light_Dialog_Alert;
            String loadingMsg = "ja".equals(Locale.getDefault().getLanguage()) ? "読み込み中..." : "Loading document...";
            AlertDialog dlg = new AlertDialog.Builder(this, dialogTheme)
                    .setMessage(loadingMsg)
                    .setCancelable(true)
                    .setNegativeButton(getStringResourceByName("toolbar_cancel"), (d, w) -> {
                        openTaskGeneration.incrementAndGet();
                        isOpeningDocument = false;
                    })
                    .setOnCancelListener(d -> {
                        openTaskGeneration.incrementAndGet();
                        isOpeningDocument = false;
                    })
                    .create();
            dlg.setOnShowListener(d -> {
                android.widget.Button negBtn = dlg.getButton(AlertDialog.BUTTON_NEGATIVE);
                if (negBtn != null) negBtn.setTextColor(sysAccentColor);
            });
            activeLoadingDialog = dlg;
            dlg.show();
        };
        mainHandler.postDelayed(showProgressTask, 250);

        Thread worker = new Thread(() -> {
            boolean exceededLimit = false;
            boolean openFailed = false;
            boolean readError = false;
            boolean cancelled = false;
            String displayName = "Unknown";
            long modTime = 0L;
            try {
                if ("file".equalsIgnoreCase(uri.getScheme()) && isDisallowedFileUri(uri)) {
                    openFailed = true;
                } else {
                    long declaredSize = queryDeclaredStreamSize(uri);
                    if (declaredSize > MAX_OPEN_STREAM_BYTES) {
                        exceededLimit = true;
                    } else {
                        if ("content".equalsIgnoreCase(uri.getScheme())) {
                            try (ParcelFileDescriptor checkPfd = getContentResolver().openFileDescriptor(uri, "r")) {
                                if (checkPfd != null) {
                                    verifyOpenedFdSafe(uri, checkPfd);
                                }
                            } catch (SecurityException se) {
                                openFailed = true;
                            } catch (Exception ignored) {}
                        }
                        if (!openFailed) {
                            try (InputStream inputStream = getContentResolver().openInputStream(uri)) {
                                if (inputStream == null) {
                                    openFailed = true;
                                } else {
                                    try (FileOutputStream outputStream = new FileOutputStream(tempFile)) {
                                        //noinspection ResultOfMethodCallIgnored
                                        tempFile.setReadable(false, false);
                                        //noinspection ResultOfMethodCallIgnored
                                        tempFile.setReadable(true, true);
                                        //noinspection ResultOfMethodCallIgnored
                                        tempFile.setWritable(false, false);
                                        //noinspection ResultOfMethodCallIgnored
                                        tempFile.setWritable(true, true);
                                        byte[] buffer = new byte[65536];
                                        long totalBytes = 0L;
                                        int length;
                                        while ((length = inputStream.read(buffer)) != -1) {
                                            if (openTaskGeneration.get() != taskGen || isFinishing() || isDestroyed()) {
                                                cancelled = true;
                                                break;
                                            }
                                            if (length == 0) continue;
                                            totalBytes += length;
                                            if (totalBytes > MAX_OPEN_STREAM_BYTES) {
                                                exceededLimit = true;
                                                break;
                                            }
                                            outputStream.write(buffer, 0, length);
                                        }
                                        if (!cancelled && !exceededLimit) {
                                            outputStream.flush();
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                if (!cancelled && !exceededLimit && !openFailed) {
                    displayName = getFileName(uri);
                    modTime = queryLastModified(uri);
                }
            } catch (SecurityException se) {
                openFailed = true;
            } catch (Exception e) {
                readError = true;
            } finally {
                if (cancelled || exceededLimit || openFailed || readError || openTaskGeneration.get() != taskGen) {
                    if (tempFile.exists()) {
                        //noinspection ResultOfMethodCallIgnored
                        tempFile.delete();
                    }
                }
            }

            final boolean fExceeded = exceededLimit;
            final boolean fOpenFailed = openFailed;
            final boolean fReadError = readError;
            final boolean fCancelled = cancelled;
            final String fDisplayName = displayName;
            final long fModTime = modTime;

            mainHandler.post(() -> {
                mainHandler.removeCallbacks(showProgressTask);
                if (openTaskGeneration.get() != taskGen || isFinishing() || isDestroyed() || fCancelled) {
                    if (openTaskGeneration.get() == taskGen) {
                        isOpeningDocument = false;
                        dismissLoadingDialog();
                    }
                    if (tempFile.exists()) {
                        //noinspection ResultOfMethodCallIgnored
                        tempFile.delete();
                    }
                    return;
                }
                isOpeningDocument = false;
                dismissLoadingDialog();

                if (fExceeded) {
                    if (tempFile.exists()) {
                        //noinspection ResultOfMethodCallIgnored
                        tempFile.delete();
                    }
                    String tooLargeMsg = "ja".equals(Locale.getDefault().getLanguage())
                            ? "ファイルサイズが大きすぎます（上限 256 MB）"
                            : "File exceeds maximum size limit (256 MB)";
                    Toast.makeText(MainActivity.this, tooLargeMsg, Toast.LENGTH_LONG).show();
                    return;
                }
                if (fOpenFailed || fReadError || !tempFile.exists()) {
                    if (tempFile.exists()) {
                        //noinspection ResultOfMethodCallIgnored
                        tempFile.delete();
                    }
                    Toast.makeText(MainActivity.this, getStringResourceByName(fReadError ? "msg_read_error" : "msg_open_fail"), Toast.LENGTH_SHORT).show();
                    return;
                }
                boolean opened = false;
                try {
                    opened = cmdOpenDocument(tempFile.getAbsolutePath());
                } catch (Exception ignored) {}
                if (opened) {
                    File prevTemp = activeTempOpenFile;
                    activeTempOpenFile = tempFile;
                    if (prevTemp != null && !prevTemp.equals(activeTempOpenFile)) {
                        //noinspection ResultOfMethodCallIgnored
                        prevTemp.delete();
                    }
                    currentDocumentUri = uri;
                    lastKnownModifiedTime = fModTime;
                    addRecentUri(uri);
                    cmdSetDisplayFileName(fDisplayName);
                    cmdMarkSaved();
                    restoreViewStateForUri(uri);
                    mainHandler.removeCallbacks(debouncedPreviewUpdateRunnable);
                    previewShellLoaded = false;
                    pendingPreviewShellIsMdOrMermaid = false;
                    pendingPreviewDomRefresh = false;
                    if (isLivePreviewVisible) updateLivePreviewContent(true);
                    hideSoftwareKeyboard();
                    Toast.makeText(MainActivity.this, getStringResourceByName("msg_doc_opened"), Toast.LENGTH_SHORT).show();
                } else {
                    if (tempFile.exists()) {
                        //noinspection ResultOfMethodCallIgnored
                        tempFile.delete();
                    }
                    Toast.makeText(MainActivity.this, getStringResourceByName("msg_open_fail"), Toast.LENGTH_SHORT).show();
                }
            });
        }, "miu-open-doc");
        worker.setDaemon(true);
        worker.start();
    }

    private boolean isHardwareKeyboardConnected() { return getResources().getConfiguration().keyboard == Configuration.KEYBOARD_QWERTY; }
    public void showSoftwareKeyboardIfNeeded() {
        if (!isHardwareKeyboardConnected() && (helpPopup == null || !helpPopup.isShowing())) {
            showSoftwareKeyboard();
        }
    }
    public void showSoftwareKeyboard() {
        runOnUiThread(() -> {
            // Startup/native callbacks may arrive after the query field took focus.
            if(commandPaletteOverlay!=null) return;
            if (helpPopup != null && helpPopup.isShowing()) {
                closeHelpUI();
            }
            if (searchToolbar != null && searchToolbar.getVisibility() == View.VISIBLE) {
                resetToolbarToMainInternal();
                if (toolbarPopup != null) {
                    toolbarPopup.setFocusable(false);
                    toolbarPopup.setInputMethodMode(PopupWindow.INPUT_METHOD_NOT_NEEDED);
                    toolbarPopup.update();
                }
            }
            isToolbarRequestedByTap = true;
            imeView.requestFocus();
            boolean hwKb = isHardwareKeyboardConnected();
            InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
            if (imm != null && !hwKb) {
                imm.showSoftInput(imeView, InputMethodManager.SHOW_IMPLICIT);
            }
            mainHandler.removeCallbacks(hideToolbarRunnable);
            Runnable ensureToolbarShown = () -> {
                if(commandPaletteOverlay!=null) return;
                if (!isKeyboardOpen && isToolbarRequestedByTap && (helpPopup == null || !helpPopup.isShowing()) && !isFinishing() && !isDestroyed()) {
                    int fallbackBottom = lastImeInsetVisible ? lastKeyboardHeight : lastSystemBarsBottomInset;
                    lastKeyboardHeight = fallbackBottom;
                    showToolbarPopup(fallbackBottom);
                    isKeyboardOpen = true;
                    int toolbarHeight = toolbarPopup != null && toolbarPopup.getContentView() != null && toolbarPopup.getContentView().getHeight() > 0
                            ? toolbarPopup.getContentView().getHeight()
                            : (int) (46 * getResources().getDisplayMetrics().density);
                    currentEffectiveBottomInset = fallbackBottom + toolbarHeight;
                    updateVisibleHeight(currentEffectiveBottomInset);
                    updatePreviewLayout();
                }
            };
            if (hwKb) {
                ensureToolbarShown.run();
            } else {
                mainHandler.postDelayed(ensureToolbarShown, 80);
            }
        });
    }
    public void hideSoftwareKeyboard() {
        runOnUiThread(() -> {
            if(commandPaletteOverlay!=null) return;
            isToolbarRequestedByTap = false;
            dismissCategoryPopup();
            InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
            if (imm != null) {
                if (imeView != null && imeView.getWindowToken() != null) {
                    imm.hideSoftInputFromWindow(imeView.getWindowToken(), 0);
                }
                if (getWindow() != null && getWindow().getDecorView() != null && getWindow().getDecorView().getWindowToken() != null) {
                    imm.hideSoftInputFromWindow(getWindow().getDecorView().getWindowToken(), 0);
                }
            }
            if (isKeyboardOpen && !lastImeInsetVisible) {
                mainHandler.removeCallbacks(hideToolbarRunnable);
                mainHandler.postDelayed(hideToolbarRunnable, 60);
                currentEffectiveBottomInset = lastSystemBarsBottomInset;
                updateVisibleHeight(currentEffectiveBottomInset);
                updatePreviewLayout();
            }
        });
    }

    class ImeBridgeView extends View {
        public ImeBridgeView(Context context) { super(context); setFocusable(true); setFocusableInTouchMode(true); }
        @Override public boolean onCheckIsTextEditor() { return true; }
        @Override public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
            outAttrs.inputType = InputType.TYPE_CLASS_TEXT |
                    InputType.TYPE_TEXT_FLAG_MULTI_LINE |
                    InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS |
                    InputType.TYPE_TEXT_VARIATION_FILTER;
            outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_ACTION_NONE | 0x1000000;
            outAttrs.privateImeOptions = "disableSticker=true;disableGifKeyboard=true;disableAutoCorrect=true;disablePredictiveText=true;";
            outAttrs.initialCapsMode = 0;
            return new MiuInputConnection(this, false);
        }
        @Override
        public boolean onKeyDown(int keyCode, KeyEvent event) {
            if (event.getAction() == KeyEvent.ACTION_DOWN) {
                if (handleEditorKeyCommand(keyCode, event)) return true;
            }
            return super.onKeyDown(keyCode, event);
        }
    }

    class MiuInputConnection extends BaseInputConnection {
        public MiuInputConnection(View targetView, boolean fullEditor) { super(targetView, fullEditor); }
        @Override
        public int getCursorCapsMode(int reqModes) {
            return 0;
        }
        @Override
        public CharSequence getTextBeforeCursor(int n, int flags) {
            String text = MainActivity.this.cmdGetTextBeforeCursor(n);
            return text != null ? text : "";
        }
        @Override
        public CharSequence getTextAfterCursor(int n, int flags) {
            String text = MainActivity.this.cmdGetTextAfterCursor(n);
            return text != null ? text : "";
        }
        @Override
        public CharSequence getSelectedText(int flags) {
            return MainActivity.this.cmdGetSelectedText();
        }
        @Override
        public android.view.inputmethod.ExtractedText getExtractedText(android.view.inputmethod.ExtractedTextRequest request, int flags) {
            android.view.inputmethod.ExtractedText et = new android.view.inputmethod.ExtractedText();
            String before = MainActivity.this.cmdGetTextBeforeCursor(100);
            String selected = MainActivity.this.cmdGetSelectedText();
            String after = MainActivity.this.cmdGetTextAfterCursor(100);
            if (before == null) before = "";
            if (selected == null) selected = "";
            if (after == null) after = "";
            et.text = before + selected + after;
            et.partialStartOffset = -1;
            et.partialEndOffset = -1;
            et.selectionStart = before.length();
            et.selectionEnd = before.length() + selected.length();
            return et;
        }
        @Override public boolean commitText(CharSequence text, int newCursorPosition) {
            if (text != null && text.length() > 0) {
                MainActivity.this.closeHelpUI();
            }
            if (text != null) MainActivity.this.commitText(text.toString());
            return true;
        }
        @Override public boolean setComposingText(CharSequence text, int newCursorPosition) {
            if (text != null && text.length() > 0) {
                MainActivity.this.closeHelpUI();
            }
            if (text != null) MainActivity.this.setComposingText(text.toString());
            return true;
        }
        @Override public boolean finishComposingText() {
            MainActivity.this.finishComposingTextNative();
            return super.finishComposingText();
        }
        @Override public boolean deleteSurroundingText(int beforeLength, int afterLength) {
            if (beforeLength > 0 || afterLength > 0) {
                MainActivity.this.closeHelpUI();
                MainActivity.this.deleteSurroundingTextUtf16(Math.max(0, beforeLength), Math.max(0, afterLength));
            }
            return true;
        }
        @Override public boolean sendKeyEvent(KeyEvent event) {
            if (event.getAction() == KeyEvent.ACTION_DOWN) {
                if (handleEditorKeyCommand(event.getKeyCode(), event)) return true;
            }
            return super.sendKeyEvent(event);
        }
    }

    class SearchEditText extends AppCompatEditText {
        public SearchEditText(Context context) { super(context); }
        @Override public boolean onKeyPreIme(int keyCode, KeyEvent event) {
            if (keyCode == KeyEvent.KEYCODE_BACK && event.getAction() == KeyEvent.ACTION_UP) {
                resetToolbarToMain();
                return true;
            }
            if (keyCode == KeyEvent.KEYCODE_ESCAPE && event.getAction() == KeyEvent.ACTION_UP) {
                resetToolbarToMain();
                return true;
            }
            return super.onKeyPreIme(keyCode, event);
        }
        @Override public boolean onKeyDown(int keyCode, KeyEvent event) {
            if (event.getAction() == KeyEvent.ACTION_DOWN) {
                if (MainActivity.this.helpPopup != null && MainActivity.this.helpPopup.isShowing()) {
                    MainActivity.this.closeHelpUI();
                    if (keyCode == KeyEvent.KEYCODE_F1 || keyCode == KeyEvent.KEYCODE_ESCAPE) {
                        return true;
                    }
                }
                if (keyCode == KeyEvent.KEYCODE_F1) {
                    MainActivity.this.showHelpUI();
                    return true;
                }
                boolean isCtrl = event.isCtrlPressed() || event.isMetaPressed();
                if (isCtrl) {
                    if (keyCode == KeyEvent.KEYCODE_F) { MainActivity.this.openSearchUI(false); return true; }
                    if (keyCode == KeyEvent.KEYCODE_H || keyCode == KeyEvent.KEYCODE_R) { MainActivity.this.openSearchUI(true); return true; }
                }
                if (keyCode == KeyEvent.KEYCODE_ENTER || keyCode == KeyEvent.KEYCODE_NUMPAD_ENTER) {
                    if (this == searchField) { actionFind(true); return true; }
                    else if (this == replaceField) { actionReplaceNext(); return true; }
                }
                if (keyCode == KeyEvent.KEYCODE_TAB) {
                    int dir = event.isShiftPressed() ? View.FOCUS_BACKWARD : View.FOCUS_FORWARD;
                    View next = (getParent() != null) ? getParent().focusSearch(this, dir) : null;
                    if (next != null) {
                        next.requestFocus();
                        return true;
                    }
                }
            }
            return super.onKeyDown(keyCode, event);
        }
    }

    private void updateSystemColors() {
        int isDarkInt = isDarkThemeActive() ? 1 : 0;
        sysBgColor = getThemeColor(0, isDarkInt);
        sysTextColor = getThemeColor(1, isDarkInt);
        sysGutterBgColor = getThemeColor(2, isDarkInt);
        sysGutterTextColor = getThemeColor(3, isDarkInt);
        sysAccentColor = getThemeColor(4, isDarkInt);
    }

    public int getThemeColor(int colorType, int isDarkModeInt) {
        boolean isDark = (isDarkModeInt != 0);
        int defaultBg = isDark ? 0xFF1C1C1C : 0xFFFFFFFF;
        int defaultText = isDark ? 0xFFF2F2F2 : 0xFF1E1E1E;
        int defaultGutterBg = isDark ? 0xFF1C1C1C : 0xFFF7F7F7;
        int defaultGutterText = isDark ? 0xFF737373 : 0xFF999999;
        int defaultAccent = isDark ? 0xFF8AB4F8 : 0xFF1A73E8;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            try {
                int resId = 0;
                switch (colorType) {
                    case 0: resId = isDark ? android.R.color.system_neutral1_900 : android.R.color.system_neutral1_10; break;
                    case 1: resId = isDark ? android.R.color.system_neutral1_10 : android.R.color.system_neutral1_900; break;
                    case 2: resId = isDark ? android.R.color.system_neutral2_900 : android.R.color.system_neutral2_50; break;
                    case 3: resId = isDark ? android.R.color.system_neutral2_400 : android.R.color.system_neutral2_600; break;
                    case 4: resId = isDark ? android.R.color.system_accent1_100 : android.R.color.system_accent1_300; break;
                }
                if (resId != 0) return getResources().getColor(resId, getTheme());
            } catch (Exception e) {}
        }
        switch (colorType) {
            case 0: return defaultBg; case 1: return defaultText;
            case 2: return defaultGutterBg; case 3: return defaultGutterText;
            case 4: return defaultAccent; default: return 0xFF000000;
        }
    }

    @Override public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        boolean sysDark = (newConfig.uiMode & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES;
        boolean isDark = (themeModeOverride == 1) ? false : ((themeModeOverride == 2) ? true : sysDark);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) getTheme().applyStyle(android.R.style.Theme_DeviceDefault_DayNight, true);
        else getTheme().applyStyle(isDark ? android.R.style.Theme_DeviceDefault : android.R.style.Theme_DeviceDefault_Light, true);
        updateSystemColors();
        updateSystemUI(isDark);
        if (overlayTitleView != null) {
            overlayTitleView.setTextColor(sysAccentColor);
        }
        dismissCategoryPopup();
        if (toolbarPopup != null && toolbarPopup.getContentView() != null) {
            View root = toolbarPopup.getContentView();
            updateViewColors(root);
            updateToolbarToggleStates();
        }
        if (isLivePreviewVisible) {
            previewShellLoaded = false;
            updateLivePreviewContent(true);
            updatePreviewLayout();
        }
        InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
        if (imm != null && imeView != null) imm.restartInput(imeView);
        if (rootView != null && Build.VERSION.SDK_INT >= Build.VERSION_CODES.KITKAT) {
            rootView.requestApplyInsets();
        }
    }

    private void updateViewColors(View view) {
        if ("borderLine".equals(view.getTag())) {
            view.setBackgroundColor((sysGutterTextColor & 0x00FFFFFF) | 0x40000000);
            return;
        }
        if ("pillSep".equals(view.getTag())) {
            view.setBackgroundColor(getToolbarBorderColor());
            return;
        }
        if ("pillContainer".equals(view.getTag())) {
            if (view.getBackground() instanceof GradientDrawable) {
                float density = getResources().getDisplayMetrics().density;
                GradientDrawable gd = (GradientDrawable) view.getBackground();
                gd.setColor(getToolbarPillBgColor());
                gd.setStroke(Math.max(1, Math.round(0.6f * density)), getToolbarBorderColor());
            }
        } else if ("searchContainer".equals(view.getTag())) {
            view.setBackgroundColor((sysGutterBgColor & 0x00FFFFFF) | 0xF2000000);
        }
        if (view instanceof AppCompatEditText) {
            AppCompatEditText et = (AppCompatEditText) view;
            et.setTextColor(sysTextColor);
            et.setHintTextColor((sysTextColor & 0x00FFFFFF) | 0x80000000);
            if (et.getBackground() instanceof GradientDrawable) {
                ((GradientDrawable) et.getBackground()).setColor((sysBgColor & 0x00FFFFFF) | 0x80000000);
            }
        } else if (view instanceof TextView) {
            TextView tv = (TextView) view;
            tv.setTextColor(sysTextColor);
            android.graphics.drawable.Drawable[] drawables = tv.getCompoundDrawables();
            if (drawables != null) {
                for (android.graphics.drawable.Drawable d : drawables) {
                    if (d instanceof ToolbarIconDrawable) {
                        ((ToolbarIconDrawable) d).setColor(sysTextColor);
                    }
                }
            }
        } else if (view instanceof android.widget.ImageView) {
            android.graphics.drawable.Drawable d = ((android.widget.ImageView) view).getDrawable();
            if (d instanceof ToolbarIconDrawable) {
                ((ToolbarIconDrawable) d).setColor(sysTextColor);
            }
        } else if (view instanceof ViewGroup) {
            ViewGroup vg = (ViewGroup) view;
            for (int i = 0; i < vg.getChildCount(); i++) updateViewColors(vg.getChildAt(i));
        }
    }

    public void setOverlayTitle(String title) {
        runOnUiThread(() -> {
            setTitle(title);
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.LOLLIPOP) {
                try {
                    setTaskDescription(new android.app.ActivityManager.TaskDescription(title));
                } catch (Exception e) {
                }
            }
            if (overlayTitleView != null) overlayTitleView.setText(title);
        });
    }

    @Override
    protected void onDestroy() {
        closeCommandPalette();
        openTaskGeneration.incrementAndGet();
        isOpeningDocument = false;
        dismissLoadingDialog();
        if (sActiveInstance == this) {
            saveCurrentViewState();
            sActiveInstance = null;
        }
        mainHandler.removeCallbacksAndMessages(null);
        if (imeView != null) {
            imeView.removeCallbacks(null);
        }
        if (activeAlertDialog != null) {
            if (activeAlertDialog.isShowing()) {
                try {
                    activeAlertDialog.dismiss();
                } catch (Exception ignored) {}
            }
            activeAlertDialog = null;
        }
        dismissCategoryPopup();
        if (toolbarPopup != null) {
            if (toolbarPopup.isShowing()) {
                try {
                    toolbarPopup.dismiss();
                } catch (Exception ignored) {}
            }
            toolbarPopup = null;
        }
        if (helpPopup != null) {
            if (helpPopup.isShowing()) {
                try {
                    helpPopup.dismiss();
                } catch (Exception ignored) {}
            }
            helpPopup = null;
        }
        if (previewPopup != null) {
            if (previewPopup.isShowing()) {
                try {
                    previewPopup.dismiss();
                } catch (Exception ignored) {}
            }
            previewPopup = null;
        }
        if (titleOverlayPopup != null) {
            if (titleOverlayPopup.isShowing()) {
                try {
                    titleOverlayPopup.dismiss();
                } catch (Exception ignored) {}
            }
            titleOverlayPopup = null;
        }
        if (previewWebView != null) {
            try {
                if (previewOverlayContainer != null) {
                    previewOverlayContainer.removeView(previewWebView);
                } else if (previewWebView.getParent() instanceof ViewGroup) {
                    ((ViewGroup) previewWebView.getParent()).removeView(previewWebView);
                }
                previewWebView.stopLoading();
                previewWebView.removeJavascriptInterface("miuPreview");
                previewWebView.setWebChromeClient(null);
                previewWebView.setWebViewClient(null);
                previewWebView.destroy();
            } catch (Exception ignored) {}
            previewWebView = null;
        }
        super.onDestroy();
    }

    private void showHelpUI() {
        if (helpPopup != null && helpPopup.isShowing()) return;
        cmdSetHelpVisible(true);
        hideSoftwareKeyboard();
        if (toolbarPopup != null) {
            if (toolbarPopup.isFocusable()) {
                toolbarPopup.setFocusable(false);
                toolbarPopup.setInputMethodMode(PopupWindow.INPUT_METHOD_NOT_NEEDED);
            }
            if (toolbarPopup.isShowing()) {
                toolbarPopup.dismiss();
            }
            resetToolbarToMainInternal();
        }
        isKeyboardOpen = false;
        isToolbarRequestedByTap = false;
        currentEffectiveBottomInset = 0;
        updateVisibleHeight(0);
        updatePreviewLayout();

        TextView helpText = new TextView(this);
        String versionName = "0.0.0";
        try {
            versionName = getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
        } catch (android.content.pm.PackageManager.NameNotFoundException e) {
        }
        String helpStr = getString(R.string.help_text, versionName);
        helpText.setText(helpStr);
        helpText.setTextColor(sysTextColor);
        helpText.setTextSize(14.0f);
        float density = getResources().getDisplayMetrics().density;
        int pad = (int) (24 * density);
        helpText.setPadding(pad, pad, pad, pad);
        helpText.setLineSpacing(0, 1.3f);
        GradientDrawable bg = new GradientDrawable();
        bg.setColor((sysBgColor & 0x00FFFFFF) | 0xF0000000);
        bg.setCornerRadius(16 * density);
        bg.setStroke((int) (1 * density), (sysGutterTextColor & 0x00FFFFFF) | 0x80000000);
        helpText.setBackground(bg);

        FrameLayout helpOverlay = new FrameLayout(this);
        helpOverlay.setBackgroundColor(Color.TRANSPARENT);
        FrameLayout.LayoutParams cardParams = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.CENTER);
        int margin = (int) (16 * density);
        cardParams.setMargins(margin, margin, margin, margin);
        helpOverlay.addView(helpText, cardParams);

        View.OnTouchListener dismissTouchListener = (v, event) -> {
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
                closeHelpUI();
            }
            return true;
        };
        helpOverlay.setOnTouchListener(dismissTouchListener);
        helpText.setOnTouchListener(dismissTouchListener);

        helpPopup = new PopupWindow(helpOverlay, ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
        helpPopup.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        helpPopup.setFocusable(false);
        helpPopup.setTouchable(true);
        helpPopup.setOutsideTouchable(true);
        helpPopup.setClippingEnabled(false);
        helpPopup.setInputMethodMode(PopupWindow.INPUT_METHOD_NOT_NEEDED);
        helpPopup.setAnimationStyle(android.R.style.Animation_Dialog);
        helpPopup.setTouchInterceptor((v, event) -> {
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN || event.getActionMasked() == MotionEvent.ACTION_OUTSIDE) {
                closeHelpUI();
                return true;
            }
            return false;
        });
        if (rootView != null) {
            helpPopup.showAtLocation(rootView, Gravity.CENTER, 0, 0);
        }
    }

    public void closeHelpUI() {
        if (Looper.myLooper() == Looper.getMainLooper()) {
            cmdSetHelpVisible(false);
            if (helpPopup != null) {
                if (helpPopup.isShowing()) {
                    helpPopup.dismiss();
                }
                helpPopup = null;
            }
        } else {
            runOnUiThread(() -> {
                cmdSetHelpVisible(false);
                if (helpPopup != null) {
                    if (helpPopup.isShowing()) {
                        helpPopup.dismiss();
                    }
                    helpPopup = null;
                }
            });
        }
    }
}
