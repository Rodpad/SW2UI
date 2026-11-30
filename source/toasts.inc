// SW2 front ends (shared, included into each app's main.cpp): toasts, messages and questions.
/* ---------------- Toasts and messages ---------------- */
static int messageChoice = 1;  // Start on the second, usually safer, choice.
static void showToast(const string& t, double ms) { toastText = t; toastUntil = nowMs() + ms; }
static void showMessage(const string& text, std::function<void()> then) { messageText = text; messageThen = then; messageNo = nullptr; messageAsk = false; mode = "message"; }
static void showQuestion(const string& text, const string& yes, const string& no, std::function<void()> onYes, std::function<void()> onNo) {
  messageChoice = 1; messageText = text; messageThen = onYes; messageNo = onNo; messageAsk = true; messageYesLabel = yes; messageNoLabel = no; mode = "message";
}

