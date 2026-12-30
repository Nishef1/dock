#ifndef DOCK_UIA_H
#define DOCK_UIA_H

#define __UIA_PatternIds_MODULE_DEFINED__
#define __UIA_EventIds_MODULE_DEFINED__
#define __UIA_PropertyIds_MODULE_DEFINED__
#define __UIA_TextAttributeIds_MODULE_DEFINED__
#define __UIA_ControlTypeIds_MODULE_DEFINED__
#define __UIA_AnnotationTypes_MODULE_DEFINED__
#define __UIA_StyleIds_MODULE_DEFINED__
#define __UIA_LandmarkTypeIds_MODULE_DEFINED__
#define __UIA_HeadingLevelIds_MODULE_DEFINED__
#define __UIA_ChangeIds_MODULE_DEFINED__
#define __UIA_MetadataIds_MODULE_DEFINED__
#define UIA_ScrollPatternNoScroll static uia_no_scroll
#include <uiautomationclient.h>
#undef UIA_ScrollPatternNoScroll

enum {
    UIA_InvokePatternId = 10000, UIA_ExpandCollapsePatternId = 10005, UIA_LegacyIAccessiblePatternId = 10018,
    UIA_ControlTypePropertyId = 30003, UIA_NamePropertyId = 30005, UIA_AutomationIdPropertyId = 30011,
    UIA_ClassNamePropertyId = 30012,
    UIA_ButtonControlTypeId = 50000, UIA_MenuBarControlTypeId = 50010, UIA_MenuItemControlTypeId = 50011,
    UIA_ToolBarControlTypeId = 50021, UIA_CustomControlTypeId = 50025, UIA_GroupControlTypeId = 50026,
    UIA_WindowControlTypeId = 50032, UIA_PaneControlTypeId = 50033
};

#endif
