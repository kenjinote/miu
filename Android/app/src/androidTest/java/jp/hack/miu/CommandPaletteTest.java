package jp.hack.miu;

import android.os.SystemClock;
import android.graphics.Bitmap;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.widget.EditText;
import androidx.test.core.app.ActivityScenario;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;
import org.junit.Test;
import org.junit.runner.RunWith;
import java.util.concurrent.atomic.AtomicBoolean;
import java.io.File;
import java.io.FileOutputStream;
import static org.junit.Assert.*;

/** Device tests use the real EditText, JNI bridge and document engine. */
@RunWith(AndroidJUnit4.class)
public class CommandPaletteTest {
    private static final String ORIGINAL = "first  \n second\t\nthird";

    private static <T extends View> T find(View view, Class<T> type) {
        if (type.isInstance(view)) return type.cast(view);
        if (view instanceof ViewGroup) {
            ViewGroup group = (ViewGroup)view;
            for (int i=0;i<group.getChildCount();i++) {
                T match = find(group.getChildAt(i),type);
                if (match!=null) return match;
            }
        }
        return null;
    }
    private static CommandPaletteOverlay palette(MainActivity a) {
        return a.commandPaletteOverlay;
    }
    private static EditText query(MainActivity a) {
        assertNotNull(palette(a));
        EditText field = find(palette(a),EditText.class);
        assertNotNull(field);
        return field;
    }
    private static void open(MainActivity a) {
        KeyEvent shortcut = new KeyEvent(0,0,KeyEvent.ACTION_DOWN,KeyEvent.KEYCODE_P,0,
                KeyEvent.META_CTRL_ON|KeyEvent.META_SHIFT_ON);
        assertTrue(a.handleEditorKeyCommand(KeyEvent.KEYCODE_P,shortcut));
        query(a).requestFocus();
    }
    private static void seed(ActivityScenario<MainActivity> scenario) {
        AtomicBoolean ready = new AtomicBoolean();
        long deadline = SystemClock.uptimeMillis()+15000;
        do {
            scenario.onActivity(a -> {
                a.cmdNewDocument(); a.cmdPaste(ORIGINAL);
                ready.set(ORIGINAL.equals(a.cmdGetTextContent()));
            });
            if (ready.get()) return;
            SystemClock.sleep(100);
        } while(SystemClock.uptimeMillis()<deadline);
        fail("Native document engine did not become ready");
    }
    private static void key(EditText field,int code) {
        field.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN,code));
        field.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP,code));
    }
    private static void screenshot(String name) throws Exception {
        var instrumentation=InstrumentationRegistry.getInstrumentation();
        instrumentation.waitForIdleSync();
        SystemClock.sleep(500); // Allow the system keyboard/inset animation to settle.
        Bitmap bitmap=instrumentation.getUiAutomation().takeScreenshot();
        assertNotNull("Device screenshot",bitmap);
        String output=InstrumentationRegistry.getArguments().getString("additionalTestOutputDir");
        File dir=output==null ? new File(instrumentation.getTargetContext().getExternalFilesDir(null),"palette-tests") : new File(output);
        assertTrue(dir.isDirectory() || dir.mkdirs());
        try(FileOutputStream file=new FileOutputStream(new File(dir,name+".png"))) {
            assertTrue(bitmap.compress(Bitmap.CompressFormat.PNG,100,file));
        } finally { bitmap.recycle(); }
    }

    @Test public void paletteLayoutAndQueryScreenshots() throws Exception {
        try(ActivityScenario<MainActivity> scenario=ActivityScenario.launch(MainActivity.class)) {
            seed(scenario);
            scenario.onActivity(a -> {
                open(a);
                // Reproduce the delayed startup/native keyboard callback.
                a.showSoftwareKeyboard();
                assertTrue("Query owns focus after opening",query(a).hasFocus());
            });
            screenshot("palette-empty-query");
            scenario.onActivity(a -> {
                CommandPaletteOverlay overlay=palette(a);
                assertTrue(overlay.getWidth()>0 && overlay.getHeight()>0);
                assertTrue(query(a).isShown());
                assertTrue(query(a).hasWindowFocus());
                assertTrue("Query retains focus after layout; actual="+overlay.getRootView().findFocus(),query(a).hasFocus());
                query(a).setText("ttw");
            });
            screenshot("palette-trim-match");
            scenario.onActivity(a -> query(a).setText("保存"));
            screenshot("palette-japanese-alias");
            scenario.onActivity(a -> {
                assertEquals(ORIGINAL,a.cmdGetTextContent());
                a.closeCommandPalette();
            });
        }
    }

    @Test public void compositionCannotExecuteAndTrimIsOneUndoStep() {
        try(ActivityScenario<MainActivity> scenario=ActivityScenario.launch(MainActivity.class)) {
            seed(scenario);
            scenario.onActivity(a -> {
                open(a);
                EditText field=query(a);
                InputConnection input=field.onCreateInputConnection(new EditorInfo());
                assertNotNull(input);
                assertTrue(input.setComposingText("ttw",1));
                input.performEditorAction(EditorInfo.IME_ACTION_GO);
                assertNotNull(palette(a));
                assertEquals(ORIGINAL,a.cmdGetTextContent());
                key(field,KeyEvent.KEYCODE_ESCAPE);
                assertNotNull(palette(a));
                input.finishComposingText();
                input.performEditorAction(EditorInfo.IME_ACTION_GO);
                assertNull(palette(a));
                assertEquals("first\n second\nthird",a.cmdGetTextContent());
                a.cmdUndo(); assertEquals(ORIGINAL,a.cmdGetTextContent());
                a.cmdRedo(); assertEquals("first\n second\nthird",a.cmdGetTextContent());
                open(a);
                // The most recently executed command is selected for an empty query.
                key(query(a),KeyEvent.KEYCODE_ENTER);
                assertNull(palette(a));
                assertEquals("first\n second\nthird",a.cmdGetTextContent());
                // Repeating a no-op trim must not add an empty undo transaction.
                a.cmdUndo(); assertEquals(ORIGINAL,a.cmdGetTextContent());
            });
        }
    }

    @Test public void searchCancelAndShortcutsLeaveTheDocumentUntouched() {
        try(ActivityScenario<MainActivity> scenario=ActivityScenario.launch(MainActivity.class)) {
            seed(scenario);
            scenario.onActivity(a -> {
                open(a);
                EditText field=query(a);
                for(String text:new String[]{"保存","😀","@symbol",":0","zzzzzzzzzzzz"}) {
                    field.setText(text);
                    assertEquals(ORIGINAL,a.cmdGetTextContent());
                }
                key(field,KeyEvent.KEYCODE_ENTER);
                assertNotNull(palette(a));
                a.onKeyShortcut(KeyEvent.KEYCODE_A,new KeyEvent(0,0,KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_A,0,KeyEvent.META_CTRL_ON));
                assertNull(a.cmdGetSelectedText()); // JNI returns null when there is no selection.
                key(field,KeyEvent.KEYCODE_ESCAPE);
                assertNull(palette(a));
                assertEquals(ORIGINAL,a.cmdGetTextContent());
            });
            InstrumentationRegistry.getInstrumentation().waitForIdleSync();
            scenario.onActivity(a -> {
                assertNotNull(a.getCurrentFocus());
                InputConnection input=a.getCurrentFocus().onCreateInputConnection(new EditorInfo());
                assertNotNull(input);
                input.commitText("!",1);
                assertEquals(ORIGINAL+"!",a.cmdGetTextContent());
            });
        }
    }

    @Test public void lineJumpJoinAndReopenUseTheRealNativeEngine() {
        try(ActivityScenario<MainActivity> scenario=ActivityScenario.launch(MainActivity.class)) {
            seed(scenario);
            scenario.onActivity(a -> {
                open(a); query(a).setText(":2"); key(query(a),KeyEvent.KEYCODE_ENTER);
                assertNull(palette(a)); assertEquals(2,a.cmdGetCurrentLine());
                assertEquals(ORIGINAL,a.cmdGetTextContent());
                open(a); query(a).setText("jl"); key(query(a),KeyEvent.KEYCODE_ENTER);
                assertEquals("first  \n second third",a.cmdGetTextContent());
                a.cmdUndo(); assertEquals(ORIGINAL,a.cmdGetTextContent());
                for(int i=0;i<20;i++) { open(a); a.closeCommandPalette(); }
                assertNull(palette(a)); assertEquals(ORIGINAL,a.cmdGetTextContent());
            });
        }
    }
}
