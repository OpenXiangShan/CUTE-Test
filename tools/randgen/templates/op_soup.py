"""T3 op_soup: intentionally hazard-heavy interleavings (STUB).

Requires a fence-aware slot allocator plus the watchdog (task #7) to make
timeouts diagnosable; deliberately not enabled in v1 profiles.  Registered
so the CLI can name it, but profile entries for it are rejected until the
allocator lands.
"""


class TemplateDisabledError(NotImplementedError):
    pass


def build(rng, params):
    raise TemplateDisabledError(
        "op_soup template is a v1 stub: needs fence-aware slot allocation "
        "and the progress watchdog for timeout triage")
