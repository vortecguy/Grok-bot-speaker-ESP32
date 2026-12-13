#!/bin/sh
# Installs a patched copy of Home Assistant's built-in Tuya integration as /config/custom_components/tuya.
# Why: some Tuya dimmers (product qcgkaqmaivuwfwz4, "Smart Dimmer Switch") ignore a brightness sent in the same
# cloud message as switch_led, and Home Assistant always sends the two together: the slider and "set to 50%"
# did nothing. The copy leaves switch_led out when the light is already on, and when it is off sends it alone first.
# Re-run after a Home Assistant upgrade (the copy does not follow upgrades), then restart:
#   deploy/home-assistant/patch-tuya.sh && kubectl -n home-assistant rollout restart deploy/home-assistant
# Undo: kubectl -n home-assistant exec deploy/home-assistant -- rm -rf /config/custom_components/tuya, then restart.
set -e
kubectl -n home-assistant exec -i deploy/home-assistant -- sh -s <<'EOF'
set -e
mkdir -p /config/custom_components
rm -rf /config/custom_components/tuya
cp -r /usr/src/homeassistant/homeassistant/components/tuya /config/custom_components/tuya
rm -rf /config/custom_components/tuya/__pycache__
cd /config/custom_components/tuya
# python3 -I: don't let this folder's select.py etc. stand in for the standard library.
python3 -I - <<"PY"
import json, re
m = json.load(open("manifest.json"))
const = open("/usr/src/homeassistant/homeassistant/const.py").read()
ver = ".".join(re.search(r'^%s(?:: Final)? = "?([^"\n]+)"?' % k, const, re.M).group(1)
               for k in ("MAJOR_VERSION", "MINOR_VERSION", "PATCH_VERSION"))
m["version"] = ver + ".1"
json.dump(m, open("manifest.json", "w"), indent=2)
src = open("light.py").read()
old = '''    async def async_turn_on(self, **kwargs: Any) -> None:
        """Turn on or control the light."""
        commands = self._switch_wrapper.get_update_commands(self.device, True)
'''
new = '''    async def async_turn_on(self, **kwargs: Any) -> None:
        """Turn on or control the light."""
        # Custom copy (grokbot): some Tuya dimmers (e.g. product qcgkaqmaivuwfwz4) drop a brightness that comes in
        # the same message as switch_led. So: if the light is on, leave switch_led out; if it is off, send the
        # switch on by itself first and the rest as a second message.
        commands = []
        if not self.is_on:
            await self._async_send_commands(
                self._switch_wrapper.get_update_commands(self.device, True)
            )
'''
if src.count(old) != 1:
    raise SystemExit("light.py changed upstream: the patch needs updating")
open("light.py", "w").write(src.replace(old, new))
PY
python3 -I -m py_compile light.py
echo "patched Tuya integration installed"
EOF
