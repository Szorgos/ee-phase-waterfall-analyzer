// A gui5 címe az élő tesztekhez: a saját port és a próbamotor helyi kulcsa (include/bridge_key.hpp), ahogy a felületet
// böngészőben megnyitó indítólap is átadja. A kulcs a motorral közös, elszigetelt beállítási mappából jön.
const fs = require("fs");
const path = require("path");

module.exports = function uiUrl(port) {
  const conf = process.env.XDG_CONFIG_HOME || path.join(process.env.HOME || "", ".config");
  const key = fs.readFileSync(path.join(conf, "aqulify", "bridge.key"), "utf8").trim();
  return "file://" + path.resolve(__dirname, "../../gui5/dist/index.html") + `?ws_port=${port}#aqkey=${key}`;
};
