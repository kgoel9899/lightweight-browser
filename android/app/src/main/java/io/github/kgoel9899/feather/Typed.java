package io.github.kgoel9899.feather;

import android.text.Editable;
import android.text.TextWatcher;
import java.util.function.Consumer;

/** What's in a text field, each time it changes. */
final class Typed implements TextWatcher {
    private final Consumer<String> then;
    Typed(Consumer<String> then) { this.then = then; }
    @Override public void beforeTextChanged(CharSequence s, int a, int b, int c) {}
    @Override public void onTextChanged(CharSequence s, int a, int b, int c) {}
    @Override public void afterTextChanged(Editable e) { then.accept(e.toString()); }
}
