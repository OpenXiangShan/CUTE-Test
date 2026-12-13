"""Template registry.

A template is `build(rng, params) -> GeneratedCase`.  rng is a dedicated
per-case Rng (seed derives from master|template|index), params comes from
the profile entry.  Templates must be side-effect free apart from drawing
from rng so regeneration is exact.
"""

from collections import OrderedDict


class GeneratedCase(object):
    """A rendered case plus the metadata the report stratifies on."""

    def __init__(self, filename, text, template, params, meta):
        self.filename = filename
        self.text = text
        self.template = template
        self.params = params
        self.meta = meta


from templates import load_pressure, mma_chain, op_soup  # noqa: E402

TEMPLATES = OrderedDict()
TEMPLATES["load_pressure"] = load_pressure.build
TEMPLATES["mma_chain"] = mma_chain.build
TEMPLATES["op_soup"] = op_soup.build
