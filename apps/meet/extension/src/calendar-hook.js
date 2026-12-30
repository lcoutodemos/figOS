/**
 * Page-world hook: Google Calendar desktop alerts use the Notification API.
 * Isolated content scripts cannot see those constructor calls.
 */
(() => {
  const SOURCE = "meet-fob-calendar";
  const Orig = window.Notification;
  if (typeof Orig !== "function") return;

  function report(title, options) {
    window.postMessage(
      {
        source: SOURCE,
        kind: "notification",
        title: String(title || ""),
        body: options && options.body ? String(options.body) : "",
      },
      "*",
    );
  }

  function WrappedNotification(title, options) {
    report(title, options);
    return new Orig(title, options);
  }

  WrappedNotification.prototype = Orig.prototype;
  Object.setPrototypeOf(WrappedNotification, Orig);
  WrappedNotification.requestPermission =
    Orig.requestPermission.bind(Orig);
  Object.defineProperty(WrappedNotification, "permission", {
    get() {
      return Orig.permission;
    },
  });
  window.Notification = WrappedNotification;
})();
