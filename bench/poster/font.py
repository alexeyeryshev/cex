"""Makes resources/Cinzel.ttf, the small Cinzel of the app: one weight, and only the letters that a title can have.

Usage: font.py IN OUT WEIGHT    IN is Cinzel.ttf in this folder, and the app has the weight 700. Needs fontTools."""
import sys
from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

source, target, weight = sys.argv[1], sys.argv[2], float(sys.argv[3])
font = instancer.instantiateVariableFont(TTFont(source), {"wght": weight}, inplace=False, updateFontNames=False)
options = subset.Options()
options.layout_features, options.hinting, options.name_IDs = ["kern", "calt"], False, [0, 1, 2, 3, 4, 5, 6, 13, 14]
options.drop_tables += ["DSIG", "GDEF", "STAT", "gasp", "prep"]
options.notdef_outline = True
s = subset.Subsetter(options)
s.populate(unicodes=[*range(0x20, 0x7f), 0xb7, 0xd7, 0x2013, 0x2014, 0x2018, 0x2019, 0x201c, 0x201d, 0x2026])
s.subset(font)
font.save(target)
