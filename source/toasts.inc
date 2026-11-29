// SW2 front ends (shared, included into each app's main.cpp): toasts, messages and questions.
/* ---------------- Toasts and messages ---------------- */
static void showToast(const string& t, double ms) { toastText = t; toastUntil = nowMs() + ms; }
static void showMessage(const string& text, std::function<void()> then) { messageText = text; messageThen = then; messageNo = nullptr; messageAsk = false; mode = "message"; }
static void showQuestion(const string& text, const string& yes, const string& no, std::function<void()> onYes, std::function<void()> onNo) {
  messageText = text; messageThen = onYes; messageNo = onNo; messageAsk = true; messageYesLabel = yes; messageNoLabel = no; mode = "message";
}

