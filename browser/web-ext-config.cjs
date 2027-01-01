// web-ext (lint / build / sign) settings: ship only what the browser loads.
module.exports = {
  ignoreFiles: ["web-ext-config.cjs"],
  build: { overwriteDest: true },
};
