package jp.hack.miu;

import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.text.Editable;
import android.text.InputFilter;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.TextWatcher;
import android.text.style.ForegroundColorSpan;
import android.text.style.StyleSpan;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.Locale;

/** In-window overlay; the native EditText owns composition, selection and clipboard. */
final class CommandPaletteOverlay extends FrameLayout {
    private static final int CMD_CHANGE_LANGUAGE_MODE = 67;
    private static final int CMD_GO_TO_SYMBOL = 68;

    private final MainActivity owner;
    private final EditText query;
    private final LinearLayout panel, rows;
    private final ScrollView scroll;
    private final String[] labels;
    private final int[] recent;
    private final int available, textColor, accent;
    private final boolean japanese;
    private String[] cachedSymbols = null;
    private String[] results = new String[0];
    private int selected;
    private int bottomInset, topInset;

    CommandPaletteOverlay(MainActivity owner, int bg, int fg, int accent, int[] recent, String initialQuery) {
        super(owner);
        this.owner=owner; this.textColor=fg; this.accent=accent; this.recent=recent;
        this.japanese=Locale.getDefault().getLanguage().equals("ja");
        available=owner.cmdPaletteAvailability(owner.hasOpenDocumentOnDisk());
        String[] catalog=owner.cmdPaletteCatalog();
        labels=new String[catalog.length/3];
        for(int i=0;i<labels.length;i++) {
            int resource=getResources().getIdentifier(catalog[i*3],"string",owner.getPackageName());
            labels[i]=resource==0 ? catalog[i*3+(japanese?2:1)] : getResources().getString(resource);
        }
        setClickable(true);
        setFocusable(false);
        setDescendantFocusability(ViewGroup.FOCUS_AFTER_DESCENDANTS);
        setOnClickListener(v -> owner.closeCommandPalette());
        panel=new LinearLayout(owner); panel.setOrientation(LinearLayout.VERTICAL); panel.setPadding(dp(12),dp(8),dp(12),dp(8));
        GradientDrawable background=new GradientDrawable(); background.setColor(bg); background.setCornerRadius(dp(10));
        background.setStroke(dp(1),accent); panel.setBackground(background); panel.setElevation(dp(8)); panel.setOnClickListener(v -> {});
        panel.setFocusable(false);
        addView(panel,new FrameLayout.LayoutParams(dp(560),ViewGroup.LayoutParams.WRAP_CONTENT,Gravity.TOP|Gravity.CENTER_HORIZONTAL));
        query=new EditText(owner); query.setSingleLine(true); query.setTextColor(fg); query.setHintTextColor((fg&0xffffff)|0x99000000);
        query.setPadding(dp(4),query.getPaddingTop(),dp(4),query.getPaddingBottom());
        query.setHint(R.string.palette_search); query.setContentDescription(owner.getString(R.string.palette_title));
        query.setTextSize(16); query.setFilters(new InputFilter[]{new InputFilter.LengthFilter(128)});
        query.setInputType(android.text.InputType.TYPE_CLASS_TEXT|android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        query.setImeOptions(EditorInfo.IME_ACTION_GO|EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        panel.addView(query,new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,dp(48)));
        scroll=new ScrollView(owner); rows=new LinearLayout(owner); rows.setOrientation(LinearLayout.VERTICAL);
        scroll.setFocusable(false);
        scroll.addView(rows); panel.addView(scroll,new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,dp(8*40)));
        if(initialQuery!=null && !initialQuery.isEmpty()) {
            query.setText(initialQuery);
            query.setSelection(query.getText().length());
        }
        query.addTextChangedListener(new TextWatcher() {
            public void beforeTextChanged(CharSequence s,int start,int count,int after) {}
            public void onTextChanged(CharSequence s,int start,int before,int count) { refresh(); }
            public void afterTextChanged(Editable s) {}
        });
        query.setOnKeyListener((v,key,event) -> {
            if(event.getAction()!=KeyEvent.ACTION_DOWN || composing()) return false;
            if(key==KeyEvent.KEYCODE_ESCAPE || (key==KeyEvent.KEYCODE_P && (event.isCtrlPressed()||event.isMetaPressed()) && event.isShiftPressed())) { owner.closeCommandPalette(); return true; }
            if(key==KeyEvent.KEYCODE_O && (event.isCtrlPressed()||event.isMetaPressed()) && event.isShiftPressed()) { enterSubMode("@"); return true; }
            if(key==KeyEvent.KEYCODE_DPAD_UP || key==KeyEvent.KEYCODE_DPAD_DOWN) {
                selected=Math.max(0,Math.min(results.length/5-1,selected+(key==KeyEvent.KEYCODE_DPAD_UP?-1:1))); paintSelection(); return true;
            }
            if(key==KeyEvent.KEYCODE_ENTER || key==KeyEvent.KEYCODE_NUMPAD_ENTER) { execute(); return true; }
            return false;
        });
        query.setOnEditorActionListener((v,id,event) -> { if(id==EditorInfo.IME_ACTION_GO) { execute(); return true; } return false; });
        setOnApplyWindowInsetsListener((v,insets) -> {
            if(android.os.Build.VERSION.SDK_INT>=30) {
                bottomInset=insets.getInsets(WindowInsets.Type.ime()|WindowInsets.Type.systemBars()).bottom;
                topInset=insets.getInsets(WindowInsets.Type.systemBars()).top;
            } else { bottomInset=insets.getSystemWindowInsetBottom(); topInset=insets.getSystemWindowInsetTop(); }
            resizePanel(); return insets;
        });
        refresh();
        post(this::focusQuery);
    }
    void enterSubMode(String prefix) {
        query.setText(prefix);
        query.setSelection(query.getText().length());
        query.requestFocus();
    }
    private void focusQuery() {
        // A PopupWindow's first attachment precedes layout and window focus.
        // Requesting input then targets a zero-width/unserved EditText and the
        // subsequent focus traversal can move focus to the scroll container.
        if(!isAttachedToWindow() || !hasWindowFocus() || query.getWidth()<=0 || owner.isFinishing() || owner.isDestroyed()) return;
        query.requestFocus(); requestApplyInsets();
        if(query.length()==0) query.scrollTo(0,0);
        ((InputMethodManager)owner.getSystemService(android.content.Context.INPUT_METHOD_SERVICE)).showSoftInput(query,InputMethodManager.SHOW_IMPLICIT);
    }
    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if(focused) post(this::focusQuery);
    }
    private int dp(int n) { return Math.round(n*getResources().getDisplayMetrics().density); }
    private boolean composing() { return BaseInputConnection.getComposingSpanStart(query.getText())>=0; }
    @Override protected void onSizeChanged(int w,int h,int oldw,int oldh) { super.onSizeChanged(w,h,oldw,oldh); resizePanel(); post(this::focusQuery); }
    private void resizePanel() {
        if(panel==null || scroll==null || getWidth()<=0 || getHeight()<=0) return;
        FrameLayout.LayoutParams p=(FrameLayout.LayoutParams)panel.getLayoutParams();
        p.width=Math.max(1,Math.min(dp(560),getWidth()-dp(32))); p.topMargin=topInset+dp(8); panel.setLayoutParams(p);
        LinearLayout.LayoutParams list=(LinearLayout.LayoutParams)scroll.getLayoutParams();
        list.height=Math.max(dp(40),Math.min(dp(8*40),getHeight()-bottomInset-topInset-dp(88))); scroll.setLayoutParams(list);
    }
    private void refresh() {
        String rawQuery = query.getText().toString();
        String trimmed = rawQuery.trim();
        if(trimmed.startsWith("@") && cachedSymbols==null) {
            cachedSymbols = owner.cmdPaletteExtractSymbols();
            if(cachedSymbols==null) cachedSymbols = new String[0];
        }
        results=owner.cmdPaletteSearch(rawQuery,labels,recent,available,cachedSymbols,japanese);
        if(results==null) results=new String[0]; selected=0; rows.removeAllViews();
        if(results.length==0) {
            TextView empty=new TextView(owner);
            int emptyRes = R.string.palette_empty;
            if(trimmed.startsWith("@")) emptyRes = R.string.palette_empty_symbols;
            else if(trimmed.toLowerCase(Locale.ROOT).startsWith("lang:")) emptyRes = R.string.palette_empty_languages;
            else if(trimmed.startsWith(":") || (!trimmed.isEmpty() && Character.isDigit(trimmed.charAt(0)))) emptyRes = R.string.palette_empty_line;
            empty.setText(emptyRes); empty.setTextColor(textColor); empty.setPadding(dp(8),dp(12),dp(8),dp(12)); rows.addView(empty);
        }
        for(int i=0;i<results.length/5;i++) {
            final int index=i;
            LinearLayout row=new LinearLayout(owner); row.setOrientation(LinearLayout.HORIZONTAL); row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(dp(8),0,dp(8),0);
            TextView name=new TextView(owner); name.setTextSize(14); name.setTextColor(textColor); name.setSingleLine(true); name.setEllipsize(android.text.TextUtils.TruncateAt.END);
            TextView badge=new TextView(owner); badge.setTextSize(12); badge.setTextColor(textColor); badge.setPadding(dp(12),0,0,0); badge.setSingleLine(true);
            row.addView(name,new LinearLayout.LayoutParams(0,ViewGroup.LayoutParams.WRAP_CONTENT,1));
            row.addView(badge,new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,ViewGroup.LayoutParams.WRAP_CONTENT));
            String label=results[i*5+1], shortcut=results[i*5+2];
            SpannableString text=new SpannableString(label);
            long mask=new java.math.BigInteger(results[i*5+3]).longValue();
            for(int k=0;k<label.length() && k<64;k++) if((mask&(1L<<k))!=0) {
                text.setSpan(new ForegroundColorSpan(accent),k,k+1,Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                text.setSpan(new StyleSpan(Typeface.BOLD),k,k+1,Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            }
            name.setText(text); badge.setText(shortcut); row.setContentDescription(shortcut.isEmpty() ? label : (label+" "+shortcut));
            row.setOnClickListener(v -> { if(!composing()) { selected=index; execute(); } });
            row.setFocusable(false);
            rows.addView(row,new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,dp(40)));
        }
        paintSelection();
    }
    private void paintSelection() {
        for(int i=0;i<rows.getChildCount();i++) rows.getChildAt(i).setBackgroundColor(results.length>0 && i==selected ? (accent&0xffffff)|0x28000000 : Color.TRANSPARENT);
        if(selected>=0 && selected<rows.getChildCount()) scroll.post(() -> { if(selected<rows.getChildCount()) rows.getChildAt(selected).requestRectangleOnScreen(new android.graphics.Rect(0,0,rows.getWidth(),dp(40)),true); });
    }
    private void execute() {
        if(composing() || results.length==0 || selected>=results.length/5) return;
        int id=Integer.parseInt(results[selected*5]), aux=Integer.parseInt(results[selected*5+4]);
        String trimmed=query.getText().toString().trim();
        if(aux==0 && id==CMD_CHANGE_LANGUAGE_MODE && !trimmed.toLowerCase(Locale.ROOT).startsWith("lang:")) {
            enterSubMode("lang:");
            return;
        }
        if(aux==0 && id==CMD_GO_TO_SYMBOL && !trimmed.startsWith("@")) {
            enterSubMode("@");
            return;
        }
        owner.closeCommandPalette(); owner.executePaletteCommand(id,aux);
    }
}
