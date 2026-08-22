// Clay "custom function" — injected verbatim (via .toString()) into the generated config
// page, so it must be fully self-contained: no require(), no referencing anything from
// index.js. See node_modules/@rebble/clay/README.md "Custom Function".
//
// Wires up the "Test Daily Readings Connection" button (config.js, ids
// testConnectionButton / testConnectionResult): fetches today's readings from Universalis
// directly from the phone's config webview and displays the result right there — no watch,
// no Bluetooth, no AppMessage involved. This isolates "can this phone reach Universalis at
// all" from "does the watch<->phone AppMessage relay work".
//
// IMPORTANT: this must NOT use XMLHttpRequest. The config page is an ordinary webview, so
// cross-origin XHR is subject to CORS — and Universalis sends no Access-Control-Allow-Origin
// header, so the browser blocks the response (onerror, status=0) even when connectivity is
// perfect. That made the old XHR-based version of this test report "no internet access" on
// phones that were online. jsonpmass.js is a genuine JSONP endpoint (it calls
// universalisCallback({...})), and <script> tags are exempt from CORS, so classic JSONP
// script injection is the reliable way to test reachability from here. The watch-side fetch
// in index.js uses the same JSONP fallback when its XHR is CORS-blocked.
module.exports = function(minified) {
  var clayConfig = this;

  clayConfig.on(clayConfig.EVENTS.AFTER_BUILD, function() {
    var button = clayConfig.getItemById('testConnectionButton');
    var result = clayConfig.getItemById('testConnectionResult');
    if (!button || !result) return;

    button.$manipulatorTarget.on('click', function() {
      result.set('Testing…');

      var now = new Date();
      var y = now.getFullYear();
      var m = ('0' + (now.getMonth() + 1)).slice(-2);
      var d = ('0' + now.getDate()).slice(-2);
      var dateStr = '' + y + m + d;
      var url = 'https://universalis.com/Europe.England.Westminster/' + dateStr + '/jsonpmass.js';

      var startedAt = Date.now();
      var done = false;
      var timeoutHandle;
      var script = document.createElement('script');

      function finish(fn) {
        if (done) return;
        done = true;
        clearTimeout(timeoutHandle);
        window.universalisCallback = function() {};
        if (script.parentNode) script.parentNode.removeChild(script);
        fn();
      }

      window.universalisCallback = function(json) {
        finish(function() {
          var ms = Date.now() - startedAt;
          var hasReading = !!(json && (json.Mass_R1 || json.Mass_G));
          result.set(
            'Success in ' + ms + 'ms. ' +
            (hasReading
              ? 'Readings for ' + dateStr + ' received and parsed OK. If the watch still ' +
                'shows an error, the problem is in the watch↔phone relay, not ' +
                'phone→internet connectivity.'
              : 'Reached Universalis, but no reading fields were found — the response ' +
                'shape may have changed.')
          );
        });
      };

      timeoutHandle = setTimeout(function() {
        finish(function() {
          result.set('Timed out after ' + (Date.now() - startedAt) + 'ms (limit 15000ms) ' +
            'reaching universalis.com. Check this phone\'s WiFi/cellular connection.');
        });
      }, 15000);

      script.onerror = function() {
        finish(function() {
          result.set('Network error after ' + (Date.now() - startedAt) + 'ms. This phone ' +
            'could not load ' + url + ' — no internet access, DNS failure, or the ' +
            'request was blocked on this device.');
        });
      };

      script.src = url;
      (document.head || document.documentElement).appendChild(script);
    });
  });
};
