"""UI/attachment helpers for the opt-in host-routed USB RNDIS adapter."""
import ehci_host
from usb_host import VirtualHub
from virtual_network import VirtualRNDISAdapter


EHCI_CHIPS = ("C3503", "C3505", "C3507")


def supported(sim):
    return type(getattr(sim, "chip", None)).__name__ in EHCI_CHIPS


def attach(sim, enabled=True):
    """Attach a host-network RNDIS adapter; share the root port with a USB stick via a hub.

    The virtual controller has one root port. If another virtual device is
    already attached, put both behind a high-speed virtual hub so the existing
    stick option remains usable. Firmware must support USB hubs and RNDIS.
    Returns the adapter, or None when disabled/unsupported.
    """
    if not enabled or not supported(sim):
        return None
    host = ehci_host.attach(sim)
    adapter = VirtualRNDISAdapter()
    if not host.connected or host.device is None:
        host.attach(adapter, "high")
        return adapter
    if isinstance(host.device, VirtualHub):
        hub = host.device
        for port in hub.ports:
            if hub.ports[port].device is None:
                hub.plug(port, adapter, "high")
                return adapter
        adapter.close()
        return None
    existing = host.device
    hub = VirtualHub(ports=2)
    host.detach()
    host.attach(hub, "high")
    hub.plug(1, existing, "high")
    hub.plug(2, adapter, "high")
    return adapter


class NetworkRow:
    """Debugger GUI control for the optional host-routed RNDIS device."""

    def __init__(self, parent, get_sim, log):
        import tkinter as tk

        self._get_sim, self._log = get_sim, log
        self.adapter = None
        row = tk.Frame(parent)
        row.pack(fill=tk.X, pady=(4, 0))
        tk.Label(row, text="Network adapter:").pack(side=tk.LEFT)
        self.enabled = tk.BooleanVar(value=False)
        tk.Checkbutton(row, text="Host network via RNDIS (at reset)", variable=self.enabled).pack(side=tk.LEFT, padx=4)
        self.status = tk.StringVar(value="off")
        tk.Label(row, textvariable=self.status, fg="#555555").pack(side=tk.LEFT, padx=8)

    def close(self):
        if self.adapter is not None:
            try:
                self.adapter.close()
            except Exception:
                pass
            self.adapter = None

    def attach(self, sim=None):
        self.close()
        sim = sim if sim is not None else self._get_sim()
        if not self.enabled.get():
            self.status.set("off")
            return None
        try:
            self.adapter = attach(sim, True)
            if self.adapter is None:
                self.status.set("unavailable (C350x EHCI required)")
                self._log("Network: not attached; this chip profile has no supported EHCI host")
                return None
            self.status.set("RNDIS · host-routed IPv4 · LAN/Internet")
            self._log("Network: RNDIS host gateway attached; guest firmware needs an RNDIS/USB-Ethernet driver")
            return self.adapter
        except Exception as exc:
            self.status.set(f"error: {exc}")
            self._log(f"Network: attach failed: {exc}")
            self.close()
            return None
