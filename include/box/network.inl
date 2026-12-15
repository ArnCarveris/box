ECS_ENUM(PcgSiteKind, {
    SiteNone, Gable, Hip, Strip, Barrier, Railing, Channel, Plateau, Portal, ApertureSite, Stack,
    Mount, Climb, Patch, Marker, RoofOpening
});

ECS_STRUCT(PcgKnot, {
    float x;
    float z;
    float height;
    bool straight;
    float depth;
    float width;
});

ECS_ENUM(PcgDoorStyle, {
    DoorAuto, DoorRound, DoorPointed, DoorFlat
});

ECS_STRUCT(PcgSite, {
    int32_t id;
    PcgSiteKind kind;
    float x;
    float z;
    float width;
    float depth;
    float elevation;
    float height;
    float pitch;
    float rotation;
    ecs_entity_t finish;
    ecs_entity_t payload;
    bool round;
    bool bays;
    bool gallery;
    bool masonry;
    bool timber;
    bool flare;
    bool open;
    bool closed;
    bool rendered;
    bool storefront;
    float sag;
    float clearance;
    int32_t host;
    int32_t crossing;
    int32_t side;
    float u;
    int32_t count;
    PcgKnot knots[32];
    PcgDoorStyle door_style;
    float inset;
});

ECS_STRUCT(PcgFinish, {
    rgb wall;
    rgb roof;
    rgb frame;
    rgb board;
    rgb stone;
    rgb trim;
    rgb metal;
    rgb glass;
    rgb accent;
});

ECS_STRUCT(PcgSocket, {
    uint64_t id;
    ecs_entity_t kind;
    int32_t owner;
    vec3 position;
    float yaw;
    float width;
    float height;
});

ECS_STRUCT(PcgSource, {
    ecs_entity_t network;
    int32_t site;
});

ECS_STRUCT(PcgSockets, {
    ecs_vec(PcgSocket) points;
});

ECS_STRUCT(PcgAt, {
    ecs_entity_t source;
    ecs_entity_t kind;
    ecs_entity_t emit;
    bool stretch;
    bool orient;
});

ECS_ENUM(PcgOperation, {
    CutOpening, BuildCrossing, FitStairs, ConnectEntrance, RepeatBays, FitGallery,
    MountSill, MountJamb, MountSide, MountPeak, MountPanel, MountRoof, MountSeam,
    SamplePatch, SampleSurface, SampleEdge, SampleArea, FitArch, FitCrown, FitFrame,
    FitCourses, FitJoint, FitBracket, FitPost, TileSurface, SpanSockets, FitGlazing, FaceCourses, FillVolume, RockFace
});

ECS_STRUCT(PcgContact, {
    PcgOperation op;
    PcgSiteKind from;
    PcgSiteKind to;
    ecs_entity_t socket;
    ecs_entity_t alternate;
    float spacing;
    float width;
    float height;
    float offset;
    float clearance;
    float threshold;
    int32_t count;
    int32_t seed;
    vec2 extent;
});

ECS_ENUM(PcgSignalKind, {
    SignalCrossing,
    SignalGradeChange,
    SignalCrenellation,
    SignalRoughCourses,
    SignalRailJoint,
    SignalChannelArch,
    SignalGap,
    SignalGapMount,
    SignalArch,
    SignalArchCrest,
    SignalSeamMount,
    SignalIntersection,
    SignalBracket,
    SignalSupport,
    SignalRoofContact,
    SignalHighSpan,
    SignalLowSpan,
    SignalGrate,
    SignalEntrance,
    SignalThreshold,
    SignalCorner,
    SignalMerge,
    SignalBay,
    SignalGableOpening,
    SignalTerrace,
    SignalSideMount,
    SignalWideMount,
    SignalLancet,
    SignalJambMount,
    SignalSillMount,
    SignalFraming,
    SignalPanelMount,
    SignalEntrySteps,
    SignalGallery,
    SignalCrown,
    SignalStackOffset,
    SignalRoofOpening,
    SignalPier,
    SignalWaterPatch,
    SignalClimber,
    SignalWallMount, SignalCount
});

ECS_STRUCT(PcgSignal, {
    PcgSignalKind kind;
});

ECS_STRUCT(PcgMatch, {
    ecs_entity_t signal;
    int32_t owner;
    vec3 position;
});

ECS_STRUCT(PcgMatches, {
    ecs_vec(PcgMatch) items;
});

ECS_STRUCT(PcgNetwork, {
    ecs_vec(PcgSite) sites;
    ecs_entity_t rule;
    ecs_entity_t finish;
    ecs_entity_t terrain;
    ecs_entity_t water;
    float cell_size;
    bool flat_trim;
});

ECS_ENUM(PcgEdit, {
    EditSelect, EditCreate, EditErase, EditUndo, EditRedo, EditReset, EditClear,
    EditNext, EditPrev, EditWidth, EditDepth, EditHeight, EditPitch, EditElevation,
    EditRotate, EditFinish, EditRoof, EditShape, EditBays, EditGallery, EditFlare,
    EditMasonry, EditClose, EditStraight, EditInsert, EditRemove, EditRule,
    EditFrame, EditZoom, EditPlan, EditDebug, EditCut, EditSnap, EditProjection, EditWalk,
    EditMove, EditTurn, EditScale, EditDelete, EditTimber, EditStorefront,
    EditChooseKnot, EditPointHeight, EditDefaultHeight, EditFlatten, EditSag, EditRendered,
    EditPointDepth, EditDoorStyle, EditInset, EditPointWidth, EditDefaultWidth, EditResetWidths
});

ECS_STRUCT(PcgTool, {
    PcgEdit op;
    float delta;
    PcgSite site;
    ecs_entity_t finishes[8];
});

ECS_STRUCT(PcgEditor, {
    ecs_entity_t view;
    ecs_entity_t actions;
    ecs_entity_t guides;
    int32_t initial;
    vec3 target;
    float yaw;
    float tilt;
    float span;
    vec2 margins;
    bool trace;
    ecs_entity_t overlay;
});

ECS_STRUCT(PcgPennant, {
    float width;
    float height;
    float fold;
    float point;
    rgb cloth[3];
    rgb trim;
    rgb rod;
    rgb bracket;
    rgb finial;
});

ECS_STRUCT(PcgDrape, {
    float spacing;
    float width;
    float height;
    float fold;
    rgb cloth[4];
    rgb clip;
});

ECS_STRUCT(PcgLancet, {
    ecs_entity_t finish;
    float width;
    float height;
});

ECS_STRUCT(PcgSelection, {
    PcgSite site;
    ecs_entity_t tool;
    PcgEdit transform;
    int32_t point;
    float point_height;
    float point_width;
    bool width_overridden;
    bool varying_width;
    float min_height;
    float max_height;
    bool overridden;
    bool profiled;
    bool inserting;
    bool gate;
});

ECS_STRUCT(PcgAdjustment, {
    ecs_entity_t action;
    float value;
    bool start;
});
