#!/usr/bin/env python3
"""The Lockbox trusts the broker through the firmware's list of authorities.

DigiCert retires the root that the broker's certificate leads to today, so a
box may not depend on that one alone (researchanddesire/rad-app#3769). These
checks read the sources for another place that hands the MQTT client a
certificate of its own; test_trusted_authorities.py covers the list.
"""
import re
import unittest
from pathlib import Path

FIRMWARE = Path(__file__).resolve().parents[1] / "firmware"


class BrokerConnection(unittest.TestCase):
    def test_only_trust_broker_decides_whom_the_client_trusts(self):
        client = (FIRMWARE / "src/services/mqtt.cpp").read_text(encoding="utf-8")
        body = re.search(r"void trustBroker\(esp_mqtt_client_config_t& config\) \{(.*?)\n\}",
                         client, re.S).group(1)
        self.assertEqual("".join(body.split()),
                         "#ifdefVERSIONDEVconfig.cert_pem=LKBX_DEV_CA_PEM;"
                         "#elseconfig.crt_bundle_attach=esp_crt_bundle_attach;#endif")
        others = []
        for path in sorted((FIRMWARE / "src").rglob("*")):
            if path.suffix not in {".cpp", ".h", ".hpp", ".inc"}:
                continue
            text = path.read_text(encoding="utf-8", errors="replace")
            if path.name == "mqtt.cpp":
                text = text.replace(body, "")
            elif "esp_mqtt_client_config_t" not in text and "BEGIN CERTIFICATE" not in text:
                continue
            others += [f"{path.name}: {found}" for found in re.findall(
                r"cert_pem|crt_bundle_attach|use_global_ca_store|BEGIN CERTIFICATE", text)]
        self.assertEqual(others, [])

    def test_the_client_is_created_with_it(self):
        text = (FIRMWARE / "src/state/LKBX.wifi.cpp").read_text(encoding="utf-8")
        self.assertLess(text.index("trustBroker(mqtt_cfg);"),
                        text.index("esp_mqtt_client_init(&mqtt_cfg)"))
        self.assertLess(text.index("trustBroker(mqtt_cfg);"),
                        text.index("rememberMqttSettings(mqtt_cfg"))


if __name__ == "__main__":
    unittest.main()
