#include "presentation/view_state.h"
#include "sessions/options_state.h"
#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include "world/world_state.h"
#include "test_check.h"

#include <deque>
#include <cstring>
#include <set>
#include <string_view>

namespace shared_engine {
namespace {

struct Collection {
    std::vector<int> rows;
};

std::deque<std::vector<void*>> arrays;
std::deque<Collection> collections;
std::set<void*> retained;
std::array<std::int32_t, 2> bounds{7, 42};
std::int32_t selected = -1;
int constructor{}, add{}, failRow{}, failConstruction{};
constexpr int otherSlot = MAX_SESSIONS - 1;

bool IsValue(void* field) {
    return field == &bounds[0] || field == &bounds[1] || field == &selected;
}

void InstallCollections() {
    apiStatiquesGeneriquesPrete = apiCompositionVuePrete = apiFabriqueEntitesPrete = true;
    apiMonde.enteteTableau = [] { return 0u; };
    apiCompositionVue.alloueTableau = [](void*, size_t n) -> void* {
        return arrays.emplace_back(n, nullptr).data();
    };
    apiCompositionVue.ecritElement = [](void*, void** entry, void* value) { *entry = value; };
    vueApi.keep = [](void* obj, bool) { CHECK(retained.insert(obj).second); return obj; };
    vueApi.release = [](void* handle) { CHECK(retained.erase(handle) == 1); };
    apiEtatOptions.typeChamp = [](const void* field) { return field; };
    vueApi.classFromType = [](const void* type) { return const_cast<void*>(type); };
    api.classGetName = [](void*) { return "List`1"; };
    vueApi.method = [](void*, const char* name, int arity) -> const void* {
        if (std::string_view(name) == ".ctor" && !arity) return &constructor;
        CHECK(std::string_view(name) == "Add" && arity == 1);
        return &add;
    };
    pointeurApi.initialiseClasse = [](void*) {};
    pointeurApi.alloueObjet = [](const void*) -> void* { return &collections.emplace_back(); };
    pointeurApi.appelle = [](const void* method, void* obj, void** args, void** exception) -> void* {
        if (method == &constructor) {
            if (failConstruction && !--failConstruction) *exception = &constructor;
        } else {
            CHECK(method == &add);
            const int row = *static_cast<int*>(args[0]);
            if (row == failRow) *exception = &add;
            else static_cast<Collection*>(obj)->rows.push_back(row);
        }
        return nullptr;
    };
    pointeurApi.litStatique = [](void* field, void* out) {
        if (IsValue(field)) std::memcpy(out, field, sizeof(std::int32_t));
        else *static_cast<void**>(out) = *static_cast<void**>(field);
    };
    apiInterface.ecritStatique = apiFabriqueEntites.ecritStatique = [](void* field, void* value) {
        if (IsValue(field)) std::memcpy(field, value, sizeof(std::int32_t));
        else *static_cast<void**>(field) = value;
    };
}

} // namespace

void CheckStaticCollections() {
    InstallCollections();
    Collection hostRows{{4}}, hostList{{7}};
    void* rows = &hostRows;
    void* list = &hostList;
    apiStatiquesGeneriques.refs = {{&rows, &rows, true, true}, {&list, &list, false}};
    ChampValStatique value{};
    value.champ = &selected;
    value.taille = sizeof(selected);
    apiStatiquesGeneriques.vals.push_back(value);

    failRow = 6;
    CHECK(!PrepareStatiquesGeneriques(1));
    CHECK(!statiquesGeneriquesRefs[1] && retained.size() == 1);
    CHECK(rows == &hostRows && list == &hostList);
    failRow = 0;
    CHECK(PrepareStatiquesGeneriques(1));
    ChangeStatiquesGeneriques(1);
    auto* first = static_cast<Collection*>(rows);
    const std::vector<int> initial{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    CHECK(first && first != &hostRows && first->rows == initial);
    CHECK(list && list != &hostList && selected == -1);
    first->rows.pop_back();
    list = nullptr;
    selected = 5;

    // A view created while another is active must inherit the host's collection policy.
    CHECK(PrepareStatiquesGeneriques(otherSlot));
    ChangeStatiquesGeneriques(otherSlot);
    CHECK(list && list != &hostList && selected == -1);
    CHECK(rows != first && static_cast<Collection*>(rows)->rows == initial);
    selected = 8;
    ChangeStatiquesGeneriques(1);
    CHECK(rows == first && first->rows.size() == 11 && !list && selected == 5);
    LibereStatiquesGeneriques(1);
    CHECK(rows == &hostRows && list == &hostList && selected == -1);
    CHECK(PrepareStatiquesGeneriques(1));
    ChangeStatiquesGeneriques(1);
    CHECK(rows != first && selected == -1 && static_cast<Collection*>(rows)->rows == initial);
    ChangeStatiquesGeneriques(otherSlot);
    CHECK(selected == 8);
    LibereStatiquesGeneriques();
    CHECK(retained.empty() && rows == &hostRows && list == &hostList && selected == -1);

    // Two plain static service references (matching StatBoostUI + StatBoostMinimizedUI) across reopen.
    int hostSvc[2]{}, bSvc[2]{}, cSvc[2]{};
    void* svcMain = &hostSvc[0];
    void* svcMini = &hostSvc[1];
    apiStatiquesGeneriques.refs = {{&svcMain, nullptr, false}, {&svcMini, nullptr, false}};
    apiStatiquesGeneriques.vals.clear();
    CHECK(PrepareStatiquesGeneriques(1));
    ChangeStatiquesGeneriques(1);
    CHECK(!svcMain && !svcMini);
    svcMain = &bSvc[0];
    svcMini = &bSvc[1];
    CHECK(PrepareStatiquesGeneriques(2));
    ChangeStatiquesGeneriques(2);
    CHECK(!svcMain && !svcMini);
    svcMain = &cSvc[0];
    svcMini = &cSvc[1];
    ChangeStatiquesGeneriques(1);
    CHECK(svcMain == &bSvc[0] && svcMini == &bSvc[1]);
    ChangeStatiquesGeneriques(0);
    CHECK(svcMain == &hostSvc[0] && svcMini == &hostSvc[1]);
    LibereStatiquesGeneriques(1);
    CHECK(PrepareStatiquesGeneriques(1));
    ChangeStatiquesGeneriques(1);
    CHECK(!svcMain && !svcMini);
    ChangeStatiquesGeneriques(2);
    CHECK(svcMain == &cSvc[0] && svcMini == &cSvc[1]);
    LibereStatiquesGeneriques();
    CHECK(retained.empty() && svcMain == &hostSvc[0] && svcMini == &hostSvc[1]);

    // TradeUiHub dynamic detection: isolate only static initonly List<AuctionHouseItemsList>
    // regardless of field order, ignoring List<TradeUi> and static literal constants.
    struct FakeField {
        int flags;
        void* type;
    };
    struct FakeClass {
        const char* name;
        std::vector<FakeField*> fields;
        FakeField* itemsField = nullptr;
        void* elemClass = nullptr;
    };
    static FakeClass clsTradeUi{"TradeUi", {}};
    static FakeClass clsAuctionItemsList{"AuctionHouseItemsList", {}};
    static FakeClass clsTradeUiArr{"TradeUi[]", {}, nullptr, &clsTradeUi};
    static FakeClass clsAuctionArr{"AuctionHouseItemsList[]", {}, nullptr, &clsAuctionItemsList};
    static FakeField fTradeItems{0x0001, &clsTradeUiArr};
    static FakeField fAuctionItems{0x0001, &clsAuctionArr};
    static FakeClass clsListTradeUi{"List`1", {}, &fTradeItems};
    static FakeClass clsListAuction{"List`1", {}, &fAuctionItems};
    static FakeField fChew{0x0010 | 0x0020, &clsListTradeUi};
    static FakeField fChex{0x0010 | 0x0040, &clsListAuction}; // static literal must be ignored
    static FakeField fChey{0x0010 | 0x0020, &clsListAuction};
    static FakeClass clsHubForward{"gmk", {&fChew, &fChex, &fChey}};
    static FakeClass clsHubReversed{"gmk", {&fChey, &fChex, &fChew}};
    static FakeClass clsHubWithoutCards{"gmk", {&fChew, &fChex}};

    const auto prevNextField = apiEtatOptions.champSuivant;
    const auto prevFieldFlags = apiEtatOptions.drapeauxChamp;
    const auto prevFieldType = apiEtatOptions.typeChamp;
    const auto prevClassName = api.classGetName;
    const auto prevGetField = api.classGetFieldFromName;
    apiEtatOptions.champSuivant = [](void* cls, void** cursor) -> void* {
        auto& fields = static_cast<FakeClass*>(cls)->fields;
        const size_t idx = reinterpret_cast<size_t>(*cursor);
        if (idx >= fields.size()) return nullptr;
        *cursor = reinterpret_cast<void*>(idx + 1);
        return fields[idx];
    };
    apiEtatOptions.drapeauxChamp = [](const void* field) { return static_cast<const FakeField*>(field)->flags; };
    apiEtatOptions.typeChamp = [](const void* field) -> const void* { return static_cast<const FakeField*>(field)->type; };
    api.classGetName = [](void* cls) { return static_cast<FakeClass*>(cls)->name; };
    api.classGetFieldFromName = [](void* cls, const char* name) -> void* {
        return std::string_view(name) == "_items" ? static_cast<FakeClass*>(cls)->itemsField : nullptr;
    };
    const auto getElem = [](void* cls) -> void* { return static_cast<FakeClass*>(cls)->elemClass; };

    CHECK(FindTradeHubAuctionListField(&clsHubForward, &clsAuctionItemsList, getElem) == &fChey);
    CHECK(FindTradeHubAuctionListField(&clsHubReversed, &clsAuctionItemsList, getElem) == &fChey);
    CHECK(FindTradeHubAuctionListField(&clsHubWithoutCards, &clsAuctionItemsList, getElem) == nullptr);
    CHECK(FindTradeHubAuctionListField(nullptr, &clsAuctionItemsList, getElem) == nullptr);
    CHECK(FindTradeHubAuctionListField(&clsHubForward, &clsAuctionItemsList, nullptr) == nullptr);

    apiEtatOptions.champSuivant = prevNextField;
    apiEtatOptions.drapeauxChamp = prevFieldFlags;
    apiEtatOptions.typeChamp = prevFieldType;
    api.classGetName = prevClassName;
    api.classGetFieldFromName = prevGetField;

    // Collection constructor failure on a non-ActionBar collection (such as TradeUiHub's
    // List<AuctionHouseItemsList>) must abort PrepareStatiquesGeneriques cleanly rather than
    // exposing a null list to the secondary session.
    Collection hostCards{{421}};
    void* cards = &hostCards;
    apiStatiquesGeneriques.refs = {{&cards, &cards, true, false}};
    failConstruction = 1;
    CHECK(!PrepareStatiquesGeneriques(1));
    CHECK(!statiquesGeneriquesRefs[1] && cards == &hostCards && retained.size() == 1);
    failConstruction = 0;
    CHECK(PrepareStatiquesGeneriques(1));
    ChangeStatiquesGeneriques(1);
    auto* cardsB = static_cast<Collection*>(cards);
    CHECK(cardsB && cardsB != &hostCards && cardsB->rows.empty());
    cardsB->rows.push_back(6625);
    CHECK(PrepareStatiquesGeneriques(2));
    ChangeStatiquesGeneriques(2);
    auto* cardsC = static_cast<Collection*>(cards);
    CHECK(cardsC && cardsC != &hostCards && cardsC != cardsB && cardsC->rows.empty());
    LibereStatiquesGeneriques(1);
    CHECK(PrepareStatiquesGeneriques(1));
    ChangeStatiquesGeneriques(1);
    CHECK(cards != cardsB && cards != &hostCards && static_cast<Collection*>(cards)->rows.empty());
    ChangeStatiquesGeneriques(0);
    CHECK(cards == &hostCards && hostCards.rows == std::vector<int>{421});
    LibereStatiquesGeneriques();
    CHECK(retained.empty() && cards == &hostCards);
}

void CheckFactoryLifetime() {
    InstallCollections();
    auto& factory = apiFabriqueEntites;
    decltype(factory.references) fields{};
    int host{}, child{}, registry{};
    fields[0] = &host;
    for (size_t i = 0; i < fields.size(); ++i) factory.references[i] = &fields[i];
    factory.bornes = {&bounds[0], &bounds[1]};
    void* converters[] = {&host, nullptr};
    factory.convertisseurs = {&converters[0], &converters[1]};
    void* owner = &registry;
    SessionSecondaire session{};
    session.compositeur = &owner;
    sessionsPubliees[1].store(&session);
    api.fieldGetValue = [](void* obj, void*, void* out) { *static_cast<void**>(out) = *static_cast<void**>(obj); };

    failConstruction = 2;
    CHECK(!PrepareFabriqueEntites(1));
    CHECK(!fabriquesEntites[1].references && retained.size() == 1 && fields[0] == &host);
    CHECK(PrepareFabriqueEntites(1));
    failConstruction = 1;
    CHECK(!PrepareConvertisseursActeurs(1));
    CHECK(!convertisseursActeurs[1]);
    CHECK(PrepareConvertisseursActeurs(1));
    ChangeFabriqueEntites(1);
    ChangeConvertisseursActeurs(1);
    CHECK(!fields[0] && fields[5] && fields[9] && fields[5] != fields[9]);
    CHECK(bounds[0] == INT32_MAX && bounds[1] == INT32_MIN);
    CHECK(converters[0] && converters[0] != &host && converters[1] == &registry);
    auto* queue = fields[5];
    fields[0] = &child;
    bounds = {-3, 10};
    CHECK(PrepareFabriqueEntites(otherSlot));
    ChangeFabriqueEntites(otherSlot);
    CHECK(!fields[0] && fields[5] != queue && bounds[0] == INT32_MAX);
    ChangeFabriqueEntites(1);
    CHECK(fields[0] == &child && fields[5] == queue && bounds[0] == -3 && bounds[1] == 10);

    int handles[5]{};
    for (auto& h : handles) retained.insert(&h);
    entitesEnAttente = {{&handles[0], &handles[1], &handles[2], 11, 0, 1},
                        {nullptr, &handles[3], nullptr, 12, 0, otherSlot},
                        {nullptr, &handles[4], nullptr, 13, 0, 1}};
    LibereFabriquesEntites(1);
    CHECK(fields[0] == &host && bounds[0] == 7 && bounds[1] == 42);
    CHECK(converters[0] == &host && !converters[1]);
    CHECK(entitesEnAttente.size() == 1 && entitesEnAttente.front().id == 12);
    CHECK(retained.count(&handles[3]) == 1 && !retained.count(&handles[4]));
    sessionsPubliees[1].store(nullptr);
    LibereFabriquesEntites();
    CHECK(retained.empty() && entitesEnAttente.empty());
}

void CheckPanelEviction() {
    struct Element { void* panel; };
    struct Entry { int hash; Element* key; };
    struct Dictionary { Entry entries[4]; int count; };
    static int host{}, child{}, remove{}, countField{}, entriesField{};
    static Element active{&host}, closed{&child}, orphan{}, transient{}, rejected{&child};
    static Dictionary a{{{1, &active}, {2, &closed}, {3, &orphan}, {-1, &closed}}, 5};
    static Dictionary b{{{4, &transient}, {5, &orphan}, {6, &rejected}, {7, nullptr}}, 4};
    apiStatiquesGeneriquesPrete = apiInterfacePrete = apiMondePrete = pointeurApiPret = true;
    for (auto* dict : {&a, &b}) {
        apiStatiquesGeneriques.dictsVisualElementPv.push_back(
            {dict, &entriesField, &countField, sizeof(Entry), offsetof(Entry, hash), offsetof(Entry, key), &remove});
    }
    apiMonde.enteteTableau = [] { return 0u; };
    apiMonde.tailleTableau = [](void*) { return 4u; };
    apiInterface.panneauVisuel = [](void* key, const void*) { return static_cast<Element*>(key)->panel; };
    pointeurApi.litStatique = [](void* field, void* out) { *static_cast<void**>(out) = field; };
    api.fieldGetValue = [](void* obj, void* field, void* out) {
        auto& dict = *static_cast<Dictionary*>(obj);
        if (field == &entriesField) *static_cast<void**>(out) = dict.entries;
        else { CHECK(field == &countField); *static_cast<int*>(out) = dict.count; }
    };
    pointeurApi.appelle = [](const void* method, void* obj, void** args, void** error) -> void* {
        CHECK(method == &remove);
        for (auto& entry : static_cast<Dictionary*>(obj)->entries) {
            if (entry.hash < 0 || entry.key != args[0]) continue;
            if (entry.key == &rejected) *error = &remove;
            else entry.hash = -1;
            return nullptr;
        }
        CHECK(false);
        return nullptr;
    };
    CHECK(PurgeDictionnairesVisualElementPanneau(&child) == 1);
    CHECK(a.entries[1].hash < 0 && b.entries[2].hash == 6);
    // Detached VisualElements (panel == nullptr) belong to pooled ListViews / cached UIHub
    // windows on surviving sessions and must stay tracked when another session closes so
    // UIUtils.Clear can remove the previous item's manipulator on rebind.
    CHECK(a.entries[0].hash == 1 && a.entries[2].hash == 3);
    CHECK(b.entries[0].hash == 4 && b.entries[1].hash == 5);
    CHECK(PurgeDictionnairesVisualElementPanneau(&child) == 0);
    CHECK(PurgeDictionnairesVisualElementPanneau(nullptr) == 0);
    CHECK(a.entries[2].hash == 3 && b.entries[0].hash == 4 && b.entries[1].hash == 5);

    // Rebinding a detached pooled auction house row (previously Bilboquet) to Ortie must still find
    // its tracking entry in UIUtils after another session closed, replace the old manipulator,
    // and dispatch only Ortie on click.
    int clickedItemId = 0;
    std::vector<int> rowManipulators{6625};
    auto rebindRow = [&](Element* row, int newItemId) {
        bool tracked = false;
        for (const auto& entry : a.entries) {
            if (entry.hash >= 0 && entry.key == row) {
                tracked = true;
                break;
            }
        }
        if (tracked) rowManipulators.clear();
        rowManipulators.push_back(newItemId);
    };
    orphan.panel = &host;
    rebindRow(&orphan, 421);
    CHECK(rowManipulators.size() == 1);
    clickedItemId = rowManipulators.front(); // Clickable.ProcessDownEvent stops after first handler.
    CHECK(clickedItemId == 421);
}

} // namespace shared_engine
