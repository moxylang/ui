#define MX_INTERFACE(name) "<interface name='" MX_ATSPI name "'>"
#define MX_READ(name, type) "<property name='" name "' type='" type "' access='read'/>"
#define MX_WRITE(name, type) "<property name='" name "' type='" type "' access='readwrite'/>"
#define MX_IN(type) "<arg type='" type "' direction='in'/>"
#define MX_OUT(type) "<arg type='" type "' direction='out'/>"
#define MX_METHOD(name, args) "<method name='" name "'>" args "</method>"
#define MX_VERSION MX_READ("version", "u")
#define MX_GET(name, type) MX_METHOD(name, MX_OUT(type))

static const char mx_ax_schema[] =
  "<node>"
  MX_INTERFACE("Accessible")
    MX_VERSION
    MX_READ("Name", "s")
    MX_READ("Description", "s")
    MX_READ("Parent", "(so)")
    MX_READ("ChildCount", "i")
    MX_READ("Locale", "s")
    MX_READ("AccessibleId", "s")
    MX_READ("HelpText", "s")
    MX_METHOD("GetChildAtIndex", MX_IN("i") MX_OUT("(so)"))
    MX_GET("GetChildren", "a(so)")
    MX_GET("GetIndexInParent", "i")
    MX_GET("GetRelationSet", "a(ua(so))")
    MX_GET("GetRole", "u")
    MX_GET("GetRoleName", "s")
    MX_GET("GetLocalizedRoleName", "s")
    MX_GET("GetState", "au")
    MX_GET("GetAttributes", "a{ss}")
    MX_GET("GetApplication", "(so)")
    MX_GET("GetInterfaces", "as")
  "</interface>"
  MX_INTERFACE("Application")
    MX_READ("ToolkitName", "s")
    MX_READ("Version", "s")
    MX_READ("ToolkitVersion", "s")
    MX_READ("AtspiVersion", "s")
    MX_READ("InterfaceVersion", "u")
    MX_WRITE("Id", "i")
    MX_METHOD("GetLocale", MX_IN("u") MX_OUT("s"))
    MX_GET("GetApplicationBusAddress", "s")
  "</interface>"
  MX_INTERFACE("Component")
    MX_VERSION
    MX_METHOD("Contains", MX_IN("i") MX_IN("i") MX_IN("u") MX_OUT("b"))
    MX_METHOD("GetAccessibleAtPoint", MX_IN("i") MX_IN("i") MX_IN("u") MX_OUT("(so)"))
    MX_METHOD("GetExtents", MX_IN("u") MX_OUT("(iiii)"))
    MX_METHOD("GetPosition", MX_IN("u") MX_OUT("i") MX_OUT("i"))
    MX_METHOD("GetSize", MX_OUT("i") MX_OUT("i"))
    MX_GET("GetLayer", "u")
    MX_GET("GetMDIZOrder", "n")
    MX_GET("GrabFocus", "b")
    MX_GET("GetAlpha", "d")
  "</interface>"
  MX_INTERFACE("Action")
    MX_VERSION
    MX_READ("NActions", "i")
    MX_METHOD("GetDescription", MX_IN("i") MX_OUT("s"))
    MX_METHOD("GetName", MX_IN("i") MX_OUT("s"))
    MX_METHOD("GetLocalizedName", MX_IN("i") MX_OUT("s"))
    MX_METHOD("GetKeyBinding", MX_IN("i") MX_OUT("s"))
    MX_GET("GetActions", "a(sss)")
    MX_METHOD("DoAction", MX_IN("i") MX_OUT("b"))
  "</interface>"
  MX_INTERFACE("Value")
    MX_VERSION
    MX_READ("MinimumValue", "d")
    MX_READ("MaximumValue", "d")
    MX_READ("MinimumIncrement", "d")
    MX_WRITE("CurrentValue", "d")
    MX_READ("Text", "s")
  "</interface>"
  MX_INTERFACE("Text")
    MX_VERSION
    MX_READ("CharacterCount", "i")
    MX_READ("CaretOffset", "i")
    MX_METHOD("GetStringAtOffset", MX_IN("i") MX_IN("u") MX_OUT("s") MX_OUT("i") MX_OUT("i"))
    MX_METHOD("GetTextAtOffset", MX_IN("i") MX_IN("u") MX_OUT("s") MX_OUT("i") MX_OUT("i"))
    MX_METHOD("GetText", MX_IN("i") MX_IN("i") MX_OUT("s"))
    MX_METHOD("GetCharacterAtOffset", MX_IN("i") MX_OUT("i"))
    MX_METHOD("GetCharacterExtents", MX_IN("i") MX_IN("u")
      MX_OUT("i") MX_OUT("i") MX_OUT("i") MX_OUT("i"))
    MX_METHOD("GetRangeExtents", MX_IN("i") MX_IN("i") MX_IN("u")
      MX_OUT("i") MX_OUT("i") MX_OUT("i") MX_OUT("i"))
    MX_METHOD("GetOffsetAtPoint", MX_IN("i") MX_IN("i") MX_IN("u") MX_OUT("i"))
    MX_METHOD("SetCaretOffset", MX_IN("i") MX_OUT("b"))
    MX_GET("GetNSelections", "i")
    MX_METHOD("GetSelection", MX_IN("i") MX_OUT("i") MX_OUT("i"))
    MX_METHOD("AddSelection", MX_IN("i") MX_IN("i") MX_OUT("b"))
    MX_METHOD("SetSelection", MX_IN("i") MX_IN("i") MX_IN("i") MX_OUT("b"))
    MX_METHOD("RemoveSelection", MX_IN("i") MX_OUT("b"))
  "</interface>"
  MX_INTERFACE("EditableText")
    MX_VERSION
    MX_METHOD("SetTextContents", MX_IN("s") MX_OUT("b"))
    MX_METHOD("InsertText", MX_IN("i") MX_IN("s") MX_IN("i") MX_OUT("b"))
    MX_METHOD("CopyText", MX_IN("i") MX_IN("i"))
    MX_METHOD("CutText", MX_IN("i") MX_IN("i"))
    MX_METHOD("DeleteText", MX_IN("i") MX_IN("i") MX_OUT("b"))
    MX_METHOD("PasteText", MX_IN("i") MX_OUT("b"))
  "</interface>"
  MX_INTERFACE("Cache")
    MX_VERSION
    MX_GET("GetItems", "a" MX_AX_ITEM)
    "<signal name='AddAccessible'><arg type='" MX_AX_ITEM "'/></signal>"
    "<signal name='RemoveAccessible'><arg type='(so)'/></signal>"
  "</interface>"
  "</node>";

#undef MX_INTERFACE
#undef MX_READ
#undef MX_WRITE
#undef MX_IN
#undef MX_OUT
#undef MX_METHOD
#undef MX_VERSION
#undef MX_GET
