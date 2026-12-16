#include "world/map_state.h"
#include "options_state.h"
#include "session_cleanup_policy.h"
#include "session_state.h"
#include "ui_state.h"
#include "presentation/view_state.h"
#include "world/world_state.h"
#include <client_symbols_generated.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void** DonneesReferencesFabrique(void* tableau) {
    return reinterpret_cast<void**>(static_cast<char*>(tableau) + apiMonde.enteteTableau());
}


void LibereEntiteEnAttente(const EntiteEnAttente& entree) {
    for (void* handle : {entree.population, entree.entite, entree.apparences}) {
        if (handle) vueApi.release(handle);
    }
}


void LibereEtatCarteStatique() {
    if (etatCarteStatiqueActif != 0 && parentsTuilesSessions) ChangeEtatCarteStatique(0);
    if (parentsTuilesSessions) {
        vueApi.release(parentsTuilesSessions);
        parentsTuilesSessions = nullptr;
    }
    dragCameraSessions = {};
    etatCarteStatiqueActif = 0;
}


bool PrepareEtatCarteStatique(int s) {
    if (!EstSessionSecondaire(s)) return false;
    if (parentsTuilesSessions) return true;
    if (!apiCartePrete || !apiCompositionVuePrete || !apiFabriqueEntitesPrete
        || !apiCarte.champParentTuilesStatique || !apiCarte.champDragCameraStatique) return false;
    pointeurApi.initialiseClasse(apiCarte.chargement.classe);
    pointeurApi.initialiseClasse(apiCarte.classeCameraDragTj);
    void* tableau = apiCompositionVue.alloueTableau(apiFabriqueEntites.classeObjet, MAX_SESSIONS);
    parentsTuilesSessions = tableau ? vueApi.keep(tableau, false) : nullptr;
    if (!parentsTuilesSessions) return false;
    dragCameraSessions = {};
    etatCarteStatiqueActif = 0;
    return true;
}


void ChangeEtatCarteStatique(int compte) {
    if (!parentsTuilesSessions || !EstSessionValide(compte) || compte == etatCarteStatiqueActif) return;
    void* tableau = vueApi.target(parentsTuilesSessions);
    void** refs = DonneesReferencesFabrique(tableau);
    void* parentTuiles = nullptr;
    pointeurApi.litStatique(apiCarte.champParentTuilesStatique, &parentTuiles);
    apiCompositionVue.ecritElement(tableau, &refs[etatCarteStatiqueActif], parentTuiles);
    apiInterface.ecritStatique(apiCarte.champParentTuilesStatique, refs[compte]);
    pointeurApi.litStatique(apiCarte.champDragCameraStatique, &dragCameraSessions[etatCarteStatiqueActif]);
    std::uint8_t valeurDrag = dragCameraSessions[compte];
    apiInterface.ecritStatique(apiCarte.champDragCameraStatique, &valeurDrag);
    etatCarteStatiqueActif = compte;
}


void LibereConvertisseursActeurs(int s) {
    if (s < 0) {
        if (convertisseursActeursActif != 0 && convertisseursActeurs[0]) ChangeConvertisseursActeurs(0);
        for (auto& handle : convertisseursActeurs) {
            if (handle) vueApi.release(handle);
            handle = nullptr;
        }
        return;
    }
    if (!EstSessionSecondaire(s)) return;
    if (convertisseursActeursActif == s && convertisseursActeurs[0]) ChangeConvertisseursActeurs(0);
    if (convertisseursActeurs[s]) {
        vueApi.release(convertisseursActeurs[s]);
        convertisseursActeurs[s] = nullptr;
    }
}


bool PrepareConvertisseursActeurs(int s) {
    if (!EstSessionSecondaire(s)) return false;
    if (convertisseursActeurs[s]) return true;
    if (!apiFabriqueEntitesPrete) return false;
    auto& apiFabrique = apiFabriqueEntites;
    if (!convertisseursActeurs[0]) {
        for (void* classe : {apiFabrique.classeGwn, apiFabrique.classeGwm}) {
            pointeurApi.initialiseClasse(classe);
        }
        void* tableauA = apiCompositionVue.alloueTableau(apiFabrique.classeObjet, apiFabrique.convertisseurs.size());
        convertisseursActeurs[0] = tableauA ? vueApi.keep(tableauA, false) : nullptr;
        if (!convertisseursActeurs[0]) return false;
    }
    void* tableauS = apiCompositionVue.alloueTableau(apiFabrique.classeObjet, apiFabrique.convertisseurs.size());
    convertisseursActeurs[s] = tableauS ? vueApi.keep(tableauS, false) : nullptr;
    if (!convertisseursActeurs[s]) return false;

    void** refsS = DonneesReferencesFabrique(tableauS);
    // Actor converters capture account state, so each session needs its own dictionary.
    void* classeDict = vueApi.classFromType(apiEtatOptions.typeChamp(apiFabrique.convertisseurs[0]));
    const void* constructeur = classeDict ? vueApi.method(classeDict, ".ctor", 0) : nullptr;
    void* dictionnaireS = constructeur ? pointeurApi.alloueObjet(classeDict) : nullptr;
    void* exception = nullptr;
    if (dictionnaireS) pointeurApi.appelle(constructeur, dictionnaireS, nullptr, &exception);
    if (!dictionnaireS || exception) {
        LibereConvertisseursActeurs(s);
        return false;
    }
    apiCompositionVue.ecritElement(tableauS, &refsS[0], dictionnaireS);
    void* registreS = nullptr;
    void* compS = (amorcages[s].compositeur && amorcages[s].etat != EtatAmorcage::Termine) ? amorcages[s].compositeur : nullptr;
    if (!compS) {
        if (const auto* session = sessionsPubliees[s].load(std::memory_order_acquire)) compS = session->compositeur;
    }
    if (compS) {
        api.fieldGetValue(compS, apiFabrique.champRegistreCompositeur, &registreS);
    }
    apiCompositionVue.ecritElement(tableauS, &refsS[1], registreS);
    return true;
}


void ChangeConvertisseursActeurs(int compte) {
    if (!EstSessionValide(compte) || !convertisseursActeurs[0] || !convertisseursActeurs[compte]
        || compte == convertisseursActeursActif) return;
    void* tableauSortie = vueApi.target(convertisseursActeurs[convertisseursActeursActif]);
    void** refsSortie = DonneesReferencesFabrique(tableauSortie);
    void** refsEntree = DonneesReferencesFabrique(vueApi.target(convertisseursActeurs[compte]));
    const auto& apiFabrique = apiFabriqueEntites;
    for (size_t i = 0; i < apiFabrique.convertisseurs.size(); ++i) {
        void* champ = apiFabrique.convertisseurs[i];
        void* valeur = nullptr;
        pointeurApi.litStatique(champ, &valeur);
        apiCompositionVue.ecritElement(tableauSortie, &refsSortie[i], valeur);
        apiFabrique.ecritStatique(champ, refsEntree[i]);
    }
    convertisseursActeursActif = compte;
}


void LibereFabriquesEntites(int s) {
    if (s < 0) {
        if (fabriqueEntitesActive != 0 && fabriquesEntites[0].references) ChangeFabriqueEntites(0);
        LibereStatiquesGeneriques(-1);
        LibereConvertisseursActeurs(-1);
        for (const auto& entree : entitesEnAttente) LibereEntiteEnAttente(entree);
        entitesEnAttente.clear();
        for (auto& fabrique : fabriquesEntites) {
            if (fabrique.references) vueApi.release(fabrique.references);
            fabrique = {};
        }
        fabriqueInitialisee = {};
        return;
    }
    if (!EstSessionSecondaire(s)) return;
    if (fabriqueEntitesActive == s && fabriquesEntites[0].references) ChangeFabriqueEntites(0);
    LibereStatiquesGeneriques(s);
    LibereConvertisseursActeurs(s);
    for (size_t i = 0; i < entitesEnAttente.size();) {
        if (entitesEnAttente[i].session == s) {
            LibereEntiteEnAttente(entitesEnAttente[i]);
            entitesEnAttente[i] = entitesEnAttente.back();
            entitesEnAttente.pop_back();
        } else {
            ++i;
        }
    }
    if (fabriquesEntites[s].references) vueApi.release(fabriquesEntites[s].references);
    fabriquesEntites[s] = {};
    fabriqueInitialisee[s] = false;
}


bool PrepareFabriqueEntites(int s) {
    if (!EstSessionSecondaire(s)) return false;
    if (fabriquesEntites[s].references) return true;
    auto& apiFabrique = apiFabriqueEntites;
    if (!fabriquesEntites[0].references) {
        for (void* classe : {apiFabrique.classeEntites, apiFabrique.classeSolvers, apiFabrique.classeOptions,
                             apiFabrique.classeWs, apiFabrique.classeYh, apiFabrique.classeTn,
                             apiFabrique.classeApparences}) {
            if (classe) pointeurApi.initialiseClasse(classe);
        }
        void* tableauA = apiCompositionVue.alloueTableau(apiFabrique.classeObjet, apiFabrique.references.size());
        fabriquesEntites[0].references = tableauA ? vueApi.keep(tableauA, false) : nullptr;
        if (!fabriquesEntites[0].references) return false;
    }
    void* tableauS = apiCompositionVue.alloueTableau(apiFabrique.classeObjet, apiFabrique.references.size());
    fabriquesEntites[s].references = tableauS ? vueApi.keep(tableauS, false) : nullptr;
    if (!fabriquesEntites[s].references) return false;

    void** referencesS = DonneesReferencesFabrique(tableauS);
    // The reusable entity queue and solver registry hold mutable session state.
    for (size_t index : {5u, 9u}) {
        void* classe = vueApi.classFromType(apiEtatOptions.typeChamp(apiFabrique.references[index]));
        const void* constructeur = classe ? vueApi.method(classe, ".ctor", 0) : nullptr;
        void* objet = constructeur ? pointeurApi.alloueObjet(classe) : nullptr;
        void* exception = nullptr;
        if (objet) pointeurApi.appelle(constructeur, objet, nullptr, &exception);
        if (!objet || exception) {
            LibereFabriquesEntites(s);
            return false;
        }
        apiCompositionVue.ecritElement(tableauS, &referencesS[index], objet);
    }
    fabriquesEntites[s].bornes = {INT32_MAX, INT32_MIN};
    return true;
}


void ChangeFabriqueEntites(int compte) {
    if (!EstSessionValide(compte) || !fabriquesEntites[0].references || !fabriquesEntites[compte].references
        || compte == fabriqueEntitesActive) return;
    auto& sortie = fabriquesEntites[fabriqueEntitesActive];
    const auto& entree = fabriquesEntites[compte];
    void* tableauSortie = vueApi.target(sortie.references);
    void** referencesSortie = DonneesReferencesFabrique(tableauSortie);
    void** referencesEntree = DonneesReferencesFabrique(vueApi.target(entree.references));
    const auto& apiFabrique = apiFabriqueEntites;
    for (size_t i = 0; i < apiFabrique.references.size(); ++i) {
        void* champ = apiFabrique.references[i];
        void* valeur = nullptr;
        pointeurApi.litStatique(champ, &valeur);
        apiCompositionVue.ecritElement(tableauSortie, &referencesSortie[i], valeur);
        apiFabrique.ecritStatique(champ, referencesEntree[i]);
    }
    for (size_t i = 0; i < apiFabrique.bornes.size(); ++i) {
        pointeurApi.litStatique(apiFabrique.bornes[i], &sortie.bornes[i]);
        auto valeur = entree.bornes[i];
        apiFabrique.ecritStatique(apiFabrique.bornes[i], &valeur);
    }
    fabriqueEntitesActive = compte;
}


namespace {

// symbols::StaticIsolationClasses comes from the versioned symbol catalog.
// InputCustomEvent, Slot and ShopUi intentionally remain shared.

bool EstCollectionConstructible(void* classeType) {
    if (!classeType || !vueApi.method(classeType, ".ctor", 0)) return false;
    const char* nom = api.classGetName(classeType);
    if (!nom) return false;
    return std::strstr(nom, "Dictionary") != nullptr
        || std::strstr(nom, "List`") != nullptr
        || std::strstr(nom, "HashSet") != nullptr
        || std::strstr(nom, "Queue`") != nullptr
        || std::strcmp(nom, "va`1") == 0;
}

bool SeedActionBarLines(void* listClass, void* lines) {
    const void* add = vueApi.method(listClass, "Add", 1);
    if (!add) return false;

    // UIActionBar..cctor seeds rows 1 through 12 in 3.7.14.18. Other sessions' pools
    // may already have reserved some rows, so start with the constructor's defaults.
    constexpr std::int32_t rowCount = 12;
    for (std::int32_t row = 1; row <= rowCount; ++row) {
        void* args[]{&row};
        void* exception = nullptr;
        pointeurApi.appelle(add, lines, args, &exception);
        if (exception) return false;
    }
    return true;
}

void ResoutCompteursCollection(void* classeType, void*& champCount, void*& champFreeCount) {
    champCount = nullptr;
    champFreeCount = nullptr;
    if (!classeType) return;
    if (void* cnt = api.classGetFieldFromName(classeType, "_count")) {
        champCount = cnt;
        champFreeCount = api.classGetFieldFromName(classeType, "_freeCount");
        return;
    }
    if (void* sz = api.classGetFieldFromName(classeType, "_size")) {
        champCount = sz;
    }
}

std::array<char, 48> FormateLabelChamp(const char* classeNom, const char* champNom) {
    std::array<char, 48> label{};
    _snprintf_s(label.data(), label.size(), _TRUNCATE, "%s.%s",
        classeNom ? classeNom : "?", champNom ? champNom : "?");
    return label;
}

DetachedKeyRetentionTracker suiviVisualElementsDetaches;
std::uint64_t prochainBalayagePvDetachesMs = 0;
UnusedAssetRetentionTracker suiviSpritesPvInutilises;
std::uint64_t prochainBalayageSpritesPvMs = 0;

bool LitChaineIl2Cpp(void* chaine, std::wstring& out) {
    out.clear();
    if (!chaine || !apiMondePrete || !il2cppStringChars) return false;
    const int len = apiMonde.longueurChaine(chaine);
    if (len <= 0 || len > 1024) return false;
    const wchar_t* chars = il2cppStringChars(chaine);
    if (!chars) return false;
    out.assign(chars, static_cast<std::size_t>(len));
    return true;
}

bool EstSousClasseDe(void* classe, void* cible) {
    for (void* cur = classe; cur; cur = api.classGetParent(cur)) {
        if (cur == cible) return true;
    }
    return false;
}

void CollecteSpritesVisualElement(void* ve, const InspecteurSpritesUi& insp, std::vector<void*>& outSprites) {
    if (!ve) return;
    const auto* baseVe = static_cast<const char*>(ve);
    if (insp.styleDirectPret) {
        void* refVisualData = nullptr;
        std::memcpy(&refVisualData, baseVe + insp.offsetVeVisualDataRef, sizeof(refVisualData));
        if (refVisualData) {
            void* sprite = nullptr;
            std::memcpy(&sprite, static_cast<const char*>(refVisualData) + insp.offsetRefVisualDataSprite, sizeof(sprite));
            if (sprite) outSprites.push_back(sprite);
        }
    }
    if (insp.inlineStylePret) {
        void* inlineStyle = nullptr;
        api.fieldGetValue(ve, insp.champVeInlineStyle, &inlineStyle);
        if (inlineStyle) {
            void* list = nullptr;
            api.fieldGetValue(inlineStyle, insp.champInlineValuesManaged, &list);
            if (list) {
                void* items = nullptr;
                int size = 0;
                api.fieldGetValue(list, insp.champListeSvmItems, &items);
                api.fieldGetValue(list, insp.champListeSvmSize, &size);
                if (items && size > 0) {
                    const auto cap = apiMonde.tailleTableau(items);
                    const auto n = static_cast<std::uint32_t>(size) <= cap ? static_cast<std::uint32_t>(size) : cap;
                    const char* arrBase = static_cast<const char*>(items) + apiMonde.enteteTableau();
                    const auto stride = static_cast<std::size_t>(insp.strideSvm);
                    for (std::uint32_t i = 0; i < n; ++i) {
                        void* val = nullptr;
                        std::memcpy(&val, arrBase + static_cast<std::size_t>(i) * stride + insp.offsetSvmValue, sizeof(val));
                        if (val) outSprites.push_back(val);
                    }
                }
            }
        }
    }
    if (insp.classeImageUi && insp.champImageUiSprite) {
        if (EstSousClasseDe(api.objectGetClass(ve), insp.classeImageUi)) {
            void* img = nullptr;
            api.fieldGetValue(ve, insp.champImageUiSprite, &img);
            if (img) outSprites.push_back(img);
        }
    }
}

bool CollecteSpritesArbreUi(void* racine, const InspecteurSpritesUi& insp,
                            std::vector<void*>& outSprites, std::size_t& visites, std::size_t maxNoeuds) {
    if (!racine) return true;
    std::vector<void*> pile;
    pile.reserve(256);
    pile.push_back(racine);
    while (!pile.empty()) {
        void* ve = pile.back();
        pile.pop_back();
        if (!ve) continue;
        if (++visites > maxNoeuds) return false;
        CollecteSpritesVisualElement(ve, insp, outSprites);
        void* enfants = nullptr;
        api.fieldGetValue(ve, insp.champVeChildren, &enfants);
        if (!enfants) continue;
        void* items = nullptr;
        int size = 0;
        api.fieldGetValue(enfants, insp.champListeChildrenItems, &items);
        api.fieldGetValue(enfants, insp.champListeChildrenSize, &size);
        if (!items || size <= 0) continue;
        const auto cap = apiMonde.tailleTableau(items);
        const auto n = static_cast<std::uint32_t>(size) <= cap ? static_cast<std::uint32_t>(size) : cap;
        auto** elems = reinterpret_cast<void**>(static_cast<char*>(items) + apiMonde.enteteTableau());
        for (std::uint32_t i = 0; i < n; ++i) {
            if (elems[i]) pile.push_back(elems[i]);
        }
    }
    return true;
}

void CollecteSpritesScene(SceneUnity scene, const InspecteurSpritesUi& insp, std::vector<void*>& outSprites) {
    if (!insp.typeSpriteRenderer || !insp.spriteRendererSprite || !SceneDisponible(scene)) return;
    void** racines = nullptr;
    std::uint32_t nbRacines = 0;
    if (!LitRacinesScene(scene, racines, nbRacines)) return;
    for (std::uint32_t i = 0; i < nbRacines; ++i) {
        void* racine = racines[i];
        if (!vueApi.isAlive(racine, nullptr)) continue;
        void* liste = apiMonde.objetsRendus(racine, insp.typeSpriteRenderer, true, nullptr);
        if (!liste) continue;
        const auto nb = apiMonde.tailleTableau(liste);
        auto** srs = reinterpret_cast<void**>(static_cast<char*>(liste) + apiMonde.enteteTableau());
        for (std::uint32_t j = 0; j < nb; ++j) {
            void* sr = srs[j];
            if (!vueApi.isAlive(sr, nullptr)) continue;
            if (void* sp = insp.spriteRendererSprite(sr, nullptr)) {
                outSprites.push_back(sp);
            }
        }
    }
}

bool LibereHandleAddressables(void* ressource) {
    if (!ressource || !apiCartePrete || !apiMondePrete || !pointeurApiPret
        || !apiCarte.champAddrInstance || !apiCarte.champAddrRes2Handle
        || !apiCarte.champAddrRes2HandleEntries || !apiCarte.champAddrRes2HandleCount
        || !apiCarte.methodeAddrReleaseHandle
        || apiCarte.tailleEntreeRes2Handle <= 0
        || apiCarte.tailleValueRes2Handle <= 0
        || apiCarte.tailleValueRes2Handle > 64) {
        return false;
    }
    void* addrImpl = nullptr;
    pointeurApi.litStatique(apiCarte.champAddrInstance, &addrImpl);
    if (!addrImpl) return false;
    void* dict = nullptr;
    api.fieldGetValue(addrImpl, apiCarte.champAddrRes2Handle, &dict);
    if (!dict) return false;
    void* entries = nullptr;
    int count = 0;
    api.fieldGetValue(dict, apiCarte.champAddrRes2HandleEntries, &entries);
    api.fieldGetValue(dict, apiCarte.champAddrRes2HandleCount, &count);
    if (!entries || count <= 0) return false;
    const auto cap = apiMonde.tailleTableau(entries);
    const auto n = static_cast<std::uint32_t>(count) <= cap ? static_cast<std::uint32_t>(count) : cap;
    const char* base = static_cast<const char*>(entries) + apiMonde.enteteTableau();
    const auto stride = static_cast<std::size_t>(apiCarte.tailleEntreeRes2Handle);
    for (std::uint32_t i = 0; i < n; ++i) {
        const char* elem = base + static_cast<std::size_t>(i) * stride;
        std::int32_t hashCode = -1;
        std::memcpy(&hashCode, elem + apiCarte.offsetHashRes2Handle, sizeof(hashCode));
        if (hashCode < 0) continue;
        void* key = nullptr;
        std::memcpy(&key, elem + apiCarte.offsetKeyRes2Handle, sizeof(key));
        if (key != ressource) continue;
        alignas(8) std::uint8_t handleBuf[64]{};
        std::memcpy(handleBuf, elem + apiCarte.offsetValueRes2Handle,
                    static_cast<std::size_t>(apiCarte.tailleValueRes2Handle));
        void* args[1] = {handleBuf};
        void* exception = nullptr;
        pointeurApi.appelle(apiCarte.methodeAddrReleaseHandle, addrImpl, args, &exception);
        return exception == nullptr;
    }
    return false;
}

} // namespace

bool LieApiStatiquesGeneriques(HMODULE jeu) {
    auto& etat = apiStatiquesGeneriques;
    etat.classes.clear();
    etat.refs.clear();
    etat.vals.clear();
    etat.globauxObserves.clear();
    etat.dictsVisualElementPv.clear();
    etat.cacheSpritesPv = {};
    etat.dictsSpritesEnCoursPv.clear();
    etat.inspecteurSprites = {};
    if (!Resolve(jeu, "il2cpp_class_is_valuetype", etat.estTypeValeur)
        || !Resolve(jeu, "il2cpp_class_value_size", etat.tailleValeur)) {
        return false;
    }
    const char* (*nomChamp)(void*) = nullptr;
    Resolve(jeu, "il2cpp_field_get_name", nomChamp);
    constexpr int CHAMP_STATIQUE = 0x0010;
    constexpr int CHAMP_INITONLY = 0x0020;
    constexpr int CHAMP_CONST = 0x0040;
    void* actionBarClass = FindClass("Core.UILogic.GameUICore", "UIActionBar");
    void* actionBarLinePool = actionBarClass ? api.classGetFieldFromName(actionBarClass, "s_availableLines") : nullptr;

    for (const auto& desc : symbols::StaticIsolationClasses) {
        void* classe = FindClass(desc.space, desc.name);
        if (!classe) continue;
        etat.classes.push_back(classe);
        void* curseur = nullptr;
        while (void* champ = apiEtatOptions.champSuivant(classe, &curseur)) {
            const int drapeaux = apiEtatOptions.drapeauxChamp(champ);
            if (!(drapeaux & CHAMP_STATIQUE) || (drapeaux & CHAMP_CONST)) continue;
            const bool lectureSeule = (drapeaux & CHAMP_INITONLY) != 0;
            const void* typeChamp = apiEtatOptions.typeChamp(champ);
            void* classeType = typeChamp ? vueApi.classFromType(typeChamp) : nullptr;
            if (!classeType) continue;
            if (etat.estTypeValeur(classeType)) {
                if (lectureSeule) continue;
                std::uint32_t alignement = 0;
                const std::int32_t taille = etat.tailleValeur(classeType, &alignement);
                if (taille == 1 || taille == 2 || taille == 4 || taille == 8) {
                    etat.vals.push_back({champ, static_cast<std::uint8_t>(taille), {}, {}});
                }
            } else {
                if (lectureSeule && (desc.mode != symbols::StaticIsolationMode::MutableAndReadonlyCollections
                    || !EstCollectionConstructible(classeType))) continue;
                ChampRefStatique entree{champ, classeType, lectureSeule, champ == actionBarLinePool};
                ResoutCompteursCollection(classeType, entree.champCount, entree.champFreeCount);
                if (entree.champCount) {
                    entree.label = FormateLabelChamp(desc.name, nomChamp ? nomChamp(champ) : nullptr);
                }
                etat.refs.push_back(entree);
            }
        }
    }

    // Isolate the active VisualElement while keeping the per-element dictionaries
    // shared for heap diagnostics and selective cleanup.
    void* (*elementClasse)(void*) = nullptr;
    std::int32_t (*tailleElemTableau)(const void*) = nullptr;
    size_t (*offsetChamp)(void*) = nullptr;
    const bool infosDictOk = Resolve(jeu, "il2cpp_class_get_element_class", elementClasse)
        && Resolve(jeu, "il2cpp_class_array_element_size", tailleElemTableau)
        && Resolve(jeu, "il2cpp_field_get_offset", offsetChamp);
    void* classeVisualElement = FindClass("UnityEngine.UIElements", "VisualElement");
    void* classeSprite = FindClass("UnityEngine", "Sprite");

    auto scanneClasseStatiqueObservee = [&](void* cls, const char* clsLabel, bool inclureDictsVe) {
        if (!cls) return;
        void* curseur = nullptr;
        while (void* champ = apiEtatOptions.champSuivant(cls, &curseur)) {
            const int drapeaux = apiEtatOptions.drapeauxChamp(champ);
            if (!(drapeaux & CHAMP_STATIQUE) || (drapeaux & CHAMP_CONST)) continue;
            const void* typeField = apiEtatOptions.typeChamp(champ);
            void* clsField = typeField ? vueApi.classFromType(typeField) : nullptr;
            void* cnt = nullptr;
            void* freeCnt = nullptr;
            ResoutCompteursCollection(clsField, cnt, freeCnt);
            if (cnt) {
                etat.globauxObserves.push_back({
                    champ, cnt, freeCnt,
                    FormateLabelChamp(clsLabel, nomChamp ? nomChamp(champ) : nullptr)
                });
            }
            if (inclureDictsVe && infosDictOk && clsField && classeVisualElement) {
                void* chEntries = api.classGetFieldFromName(clsField, "_entries");
                void* chCount = api.classGetFieldFromName(clsField, "_count");
                const void* methodeRemove = vueApi.method(clsField, "Remove", 1);
                void* clsTab = chEntries ? vueApi.classFromType(apiEtatOptions.typeChamp(chEntries)) : nullptr;
                void* clsEnt = clsTab ? elementClasse(clsTab) : nullptr;
                void* chHash = clsEnt ? api.classGetFieldFromName(clsEnt, "hashCode") : nullptr;
                void* chKey = clsEnt ? api.classGetFieldFromName(clsEnt, "key") : nullptr;
                void* clsKey = chKey ? vueApi.classFromType(apiEtatOptions.typeChamp(chKey)) : nullptr;
                if (chEntries && chCount && methodeRemove && clsEnt && chHash && chKey
                    && clsKey == classeVisualElement) {
                    const size_t offH = offsetChamp(chHash);
                    const size_t offK = offsetChamp(chKey);
                    const std::int32_t stride = tailleElemTableau(clsEnt);
                    if (offH >= 16 && offK >= 16 && stride > 0) {
                        etat.dictsVisualElementPv.push_back({
                            champ, chEntries, chCount, stride, offH - 16, offK - 16, methodeRemove
                        });
                    }
                }
            }
        }
    };

    // StatBoost<T>.s_playedCharacterService lives on the closed generic base class
    // (StatBoost<StatBoostUiBinding> and StatBoost<StatBoostMinimizedUiBinding>).
    for (const char* derivedName : {"StatBoostUI", "StatBoostMinimizedUI"}) {
        void* derived = FindClass("Core.UILogic.CharacterSheet", derivedName);
        void* base = (derived && api.classGetParent) ? api.classGetParent(derived) : nullptr;
        void* field = base ? api.classGetFieldFromName(base, "s_playedCharacterService") : nullptr;
        bool valid = false;
        if (field) {
            const int flags = apiEtatOptions.drapeauxChamp(field);
            if ((flags & CHAMP_STATIQUE) && !(flags & CHAMP_CONST)) {
                const void* type = apiEtatOptions.typeChamp(field);
                void* fieldClass = type ? vueApi.classFromType(type) : nullptr;
                const bool isRef = fieldClass && !etat.estTypeValeur(fieldClass);
                if (isRef) {
                    etat.classes.push_back(base);
                    etat.refs.push_back({field, fieldClass, false});
                    valid = true;
                }
            }
        }
        char msg[128]{};
        _snprintf_s(msg, sizeof(msg), _TRUNCATE, "statboost_static=%s derived=%s",
                    valid ? "ok" : "missing", derivedName);
        if (valid) LogVerbose(msg);
        else Log(msg);
    }

    if (void* classePq = FindClass("", symbols::Ui_VisualElementTrackerClass)) {
        if (void* champDejn = api.classGetFieldFromName(classePq, symbols::Ui_VisualElementTrackerActiveField)) {
            etat.classes.push_back(classePq);
            etat.refs.push_back({champDejn, nullptr, false});
        }
        scanneClasseStatiqueObservee(classePq, symbols::Ui_VisualElementTrackerClass, true);

        // Identify the sprite cache and pending loads by their types. Field names vary by build.
        if (infosDictOk && classeSprite) {
            void* curseurPq = nullptr;
            while (void* champPq = apiEtatOptions.champSuivant(classePq, &curseurPq)) {
                const int drapeauxPq = apiEtatOptions.drapeauxChamp(champPq);
                if (!(drapeauxPq & CHAMP_STATIQUE) || (drapeauxPq & CHAMP_CONST)) continue;
                const void* typePq = apiEtatOptions.typeChamp(champPq);
                void* clsPq = typePq ? vueApi.classFromType(typePq) : nullptr;
                if (!clsPq) continue;
                void* chEntries = api.classGetFieldFromName(clsPq, "_entries");
                void* chCount = api.classGetFieldFromName(clsPq, "_count");
                void* chFree = api.classGetFieldFromName(clsPq, "_freeCount");
                const void* methodeRemove = vueApi.method(clsPq, "Remove", 1);
                void* clsTab = chEntries ? vueApi.classFromType(apiEtatOptions.typeChamp(chEntries)) : nullptr;
                void* clsEnt = clsTab ? elementClasse(clsTab) : nullptr;
                void* chHash = clsEnt ? api.classGetFieldFromName(clsEnt, "hashCode") : nullptr;
                void* chKey = clsEnt ? api.classGetFieldFromName(clsEnt, "key") : nullptr;
                void* chVal = clsEnt ? api.classGetFieldFromName(clsEnt, "value") : nullptr;
                void* clsKey = chKey ? vueApi.classFromType(apiEtatOptions.typeChamp(chKey)) : nullptr;
                void* clsVal = chVal ? vueApi.classFromType(apiEtatOptions.typeChamp(chVal)) : nullptr;
                if (!chEntries || !chCount || !methodeRemove || !clsEnt || !chHash || !chKey || !chVal
                    || !clsKey || clsVal != classeSprite || !etat.estTypeValeur(clsKey)) {
                    continue;
                }
                const size_t offH = offsetChamp(chHash);
                const size_t offK = offsetChamp(chKey);
                const size_t offV = offsetChamp(chVal);
                const std::int32_t stride = tailleElemTableau(clsEnt);
                std::uint32_t alignKey = 0;
                const std::int32_t szKey = etat.tailleValeur(clsKey, &alignKey);
                if (offH >= 16 && offK >= 16 && offV >= 16 && stride > 0 && szKey > 0 && szKey <= 32
                    && static_cast<std::int32_t>((offK - 16) + static_cast<size_t>(szKey)) <= stride
                    && static_cast<std::int32_t>((offV - 16) + sizeof(void*)) <= stride) {
                    etat.cacheSpritesPv = {
                        champPq, chEntries, chCount, chFree, clsKey,
                        stride, szKey, offH - 16, offK - 16, offV - 16, 0, false, methodeRemove
                    };
                    if (void* chItem1 = api.classGetFieldFromName(clsKey, "Item1")) {
                        const size_t offI1 = offsetChamp(chItem1);
                        if (offI1 >= 16 && static_cast<std::int32_t>((offI1 - 16) + sizeof(void*)) <= szKey) {
                            etat.cacheSpritesPv.offsetKeyItem1 = offI1 - 16;
                            etat.cacheSpritesPv.hasKeyItem1 = true;
                        }
                    }
                    break;
                }
            }
            if (etat.cacheSpritesPv.champ && etat.cacheSpritesPv.classeCle) {
                void* curseurEnCours = nullptr;
                while (void* champPq = apiEtatOptions.champSuivant(classePq, &curseurEnCours)) {
                    if (champPq == etat.cacheSpritesPv.champ) continue;
                    const int drapeauxPq = apiEtatOptions.drapeauxChamp(champPq);
                    if (!(drapeauxPq & CHAMP_STATIQUE) || (drapeauxPq & CHAMP_CONST)) continue;
                    const void* typePq = apiEtatOptions.typeChamp(champPq);
                    void* clsPq = typePq ? vueApi.classFromType(typePq) : nullptr;
                    if (!clsPq) continue;
                    void* chEntries = api.classGetFieldFromName(clsPq, "_entries");
                    void* chCount = api.classGetFieldFromName(clsPq, "_count");
                    void* clsTab = chEntries ? vueApi.classFromType(apiEtatOptions.typeChamp(chEntries)) : nullptr;
                    void* clsEnt = clsTab ? elementClasse(clsTab) : nullptr;
                    void* chHash = clsEnt ? api.classGetFieldFromName(clsEnt, "hashCode") : nullptr;
                    void* chKey = clsEnt ? api.classGetFieldFromName(clsEnt, "key") : nullptr;
                    void* clsKey = chKey ? vueApi.classFromType(apiEtatOptions.typeChamp(chKey)) : nullptr;
                    if (!chEntries || !chCount || !clsEnt || !chHash || !chKey
                        || clsKey != etat.cacheSpritesPv.classeCle) {
                        continue;
                    }
                    const size_t offH = offsetChamp(chHash);
                    const size_t offK = offsetChamp(chKey);
                    const std::int32_t stride = tailleElemTableau(clsEnt);
                    if (offH >= 16 && offK >= 16 && stride > 0
                        && static_cast<std::int32_t>((offK - 16) + static_cast<size_t>(etat.cacheSpritesPv.tailleCle)) <= stride) {
                        etat.dictsSpritesEnCoursPv.push_back({
                            champPq, chEntries, chCount, stride, offH - 16, offK - 16
                        });
                    }
                }
            }
        }
    }

    // Include shared UI and asset caches in heap diagnostics and detached-key cleanup.
    scanneClasseStatiqueObservee(FindClass("Core.UILogic", "DofusCursor"), "DofusCursor", true);
    scanneClasseStatiqueObservee(FindClass("Core.UILogic.TradeCenter", "ItemDetails"), "ItemDetails", true);
    scanneClasseStatiqueObservee(FindClass("Core.UILogic.InfiniteDream", "MapRoomData"), "MapRoomData", true);
    scanneClasseStatiqueObservee(FindClass("Core.UILogic.Grimoire.AchievementItems", "AchievementItem"), "AchievementItem", true);
    scanneClasseStatiqueObservee(FindClass("", symbols::Ui_MapUiClass), symbols::Ui_MapUiClass, false);

    // Check UI trees and scene renderers before evicting cached sprites.
    if (infosDictOk && classeVisualElement) {
        auto& insp = etat.inspecteurSprites;
        if (void* chChildren = api.classGetFieldFromName(classeVisualElement, "m_Children")) {
            void* clsChildren = vueApi.classFromType(apiEtatOptions.typeChamp(chChildren));
            void* chItems = clsChildren ? api.classGetFieldFromName(clsChildren, "_items") : nullptr;
            void* chSize = clsChildren ? api.classGetFieldFromName(clsChildren, "_size") : nullptr;
            if (chItems && chSize) {
                insp.champVeChildren = chChildren;
                insp.champListeChildrenItems = chItems;
                insp.champListeChildrenSize = chSize;
            }
        }
        if (void* chStyle = api.classGetFieldFromName(classeVisualElement, "m_Style")) {
            void* clsComputed = vueApi.classFromType(apiEtatOptions.typeChamp(chStyle));
            void* chVisualData = clsComputed ? api.classGetFieldFromName(clsComputed, "visualData") : nullptr;
            void* clsDataRef = chVisualData ? vueApi.classFromType(apiEtatOptions.typeChamp(chVisualData)) : nullptr;
            void* chMRef = clsDataRef ? api.classGetFieldFromName(clsDataRef, "m_Ref") : nullptr;
            void* clsRefCounted = chMRef ? vueApi.classFromType(apiEtatOptions.typeChamp(chMRef)) : nullptr;
            void* chRefVal = clsRefCounted ? api.classGetFieldFromName(clsRefCounted, "value") : nullptr;
            void* clsVisualData = chRefVal ? vueApi.classFromType(apiEtatOptions.typeChamp(chRefVal)) : nullptr;
            void* chBg = clsVisualData ? api.classGetFieldFromName(clsVisualData, "backgroundImage") : nullptr;
            void* clsBg = chBg ? vueApi.classFromType(apiEtatOptions.typeChamp(chBg)) : nullptr;
            void* chSprite = clsBg ? api.classGetFieldFromName(clsBg, "m_Sprite") : nullptr;
            if (chVisualData && chMRef && chRefVal && chBg && chSprite) {
                const size_t offStyle = offsetChamp(chStyle);
                const size_t offVd = offsetChamp(chVisualData);
                const size_t offMRef = offsetChamp(chMRef);
                const size_t offRefVal = offsetChamp(chRefVal);
                const size_t offBg = offsetChamp(chBg);
                const size_t offSp = offsetChamp(chSprite);
                if (offStyle >= 16 && offVd >= 16 && offMRef >= 16
                    && offRefVal >= 16 && offBg >= 16 && offSp >= 16) {
                    insp.offsetVeVisualDataRef = offStyle + (offVd - 16) + (offMRef - 16);
                    insp.offsetRefVisualDataSprite = offRefVal + (offBg - 16) + (offSp - 16);
                    insp.styleDirectPret = true;
                }
            }
        }
        if (void* chInline = api.classGetFieldFromName(classeVisualElement, "inlineStyleAccess")) {
            void* clsInline = vueApi.classFromType(apiEtatOptions.typeChamp(chInline));
            void* chManaged = clsInline ? api.classGetFieldFromName(clsInline, "m_ValuesManaged") : nullptr;
            void* clsList = chManaged ? vueApi.classFromType(apiEtatOptions.typeChamp(chManaged)) : nullptr;
            void* chItems = clsList ? api.classGetFieldFromName(clsList, "_items") : nullptr;
            void* chSize = clsList ? api.classGetFieldFromName(clsList, "_size") : nullptr;
            void* clsTab = chItems ? vueApi.classFromType(apiEtatOptions.typeChamp(chItems)) : nullptr;
            void* clsElem = clsTab ? elementClasse(clsTab) : nullptr;
            void* chVal = clsElem ? api.classGetFieldFromName(clsElem, "value") : nullptr;
            if (chItems && chSize && clsElem && chVal) {
                const size_t offV = offsetChamp(chVal);
                const std::int32_t stride = tailleElemTableau(clsElem);
                if (offV >= 16 && stride > 0
                    && static_cast<std::int32_t>((offV - 16) + sizeof(void*)) <= stride) {
                    insp.champVeInlineStyle = chInline;
                    insp.champInlineValuesManaged = chManaged;
                    insp.champListeSvmItems = chItems;
                    insp.champListeSvmSize = chSize;
                    insp.strideSvm = stride;
                    insp.offsetSvmValue = offV - 16;
                    insp.inlineStylePret = true;
                }
            }
        }
        if (void* clsImg = FindClass("UnityEngine.UIElements", "Image")) {
            if (void* chImg = api.classGetFieldFromName(clsImg, "m_Image")) {
                insp.classeImageUi = clsImg;
                insp.champImageUiSprite = chImg;
            }
        }
        if (void* clsSr = FindClass("UnityEngine", "SpriteRenderer")) {
            insp.typeSpriteRenderer = TypeUnity(clsSr);
            BindMethod(clsSr, "get_sprite", 0, insp.spriteRendererSprite);
        }
    }

    char message[224]{};
    _snprintf_s(message, sizeof(message), _TRUNCATE,
                "statics=api_resolved classes=%zu refs=%zu vals=%zu ui_dicts=%zu sprite_cache=%d sprite_insp=%d addr_rel=%d",
                etat.classes.size(), etat.refs.size(), etat.vals.size(), etat.dictsVisualElementPv.size(),
                etat.cacheSpritesPv.champ ? 1 : 0,
                (etat.inspecteurSprites.champVeChildren && etat.inspecteurSprites.styleDirectPret
                    && etat.inspecteurSprites.inlineStylePret) ? 1 : 0,
                apiCarte.methodeAddrReleaseHandle ? 1 : 0);
    LogVerbose(message);
    return !etat.classes.empty() && (!etat.refs.empty() || !etat.vals.empty());
}

void LibereStatiquesGeneriques(int s) {
    if (s < 0) {
        if (statiquesGeneriquesActif != 0 && statiquesGeneriquesRefs[0]) {
            ChangeStatiquesGeneriques(0);
        }
        for (auto& handle : statiquesGeneriquesRefs) {
            if (handle) vueApi.release(handle);
            handle = nullptr;
        }
        for (auto& v : apiStatiquesGeneriques.vals) {
            v.valeurs = {};
        }
        statiquesGeneriquesActif = 0;
        suiviVisualElementsDetaches.Reset();
        prochainBalayagePvDetachesMs = 0;
        suiviSpritesPvInutilises.Reset();
        prochainBalayageSpritesPvMs = 0;
        return;
    }
    if (!EstSessionSecondaire(s)) return;
    if (statiquesGeneriquesActif == s && statiquesGeneriquesRefs[0]) {
        ChangeStatiquesGeneriques(0);
    }
    if (statiquesGeneriquesRefs[s]) {
        vueApi.release(statiquesGeneriquesRefs[s]);
        statiquesGeneriquesRefs[s] = nullptr;
    }
    for (auto& v : apiStatiquesGeneriques.vals) {
        v.valeurs[s] = v.defaut;
    }
}

std::uint32_t PurgeDictionnairesVisualElementPanneau(void* panneauFerme) {
    if (!panneauFerme || !apiStatiquesGeneriquesPrete || !apiInterfacePrete
        || !apiInterface.panneauVisuel || !apiMondePrete || !pointeurApiPret
        || apiStatiquesGeneriques.dictsVisualElementPv.empty()) {
        return 0;
    }
    std::uint32_t totalRetires = 0;
    std::vector<void*> aRetirer;
    for (const auto& d : apiStatiquesGeneriques.dictsVisualElementPv) {
        void* dict = nullptr;
        pointeurApi.litStatique(d.champ, &dict);
        if (!dict) continue;
        void* entries = nullptr;
        int count = 0;
        api.fieldGetValue(dict, d.champEntries, &entries);
        api.fieldGetValue(dict, d.champCount, &count);
        if (!entries || count <= 0) continue;
        const auto cap = apiMonde.tailleTableau(entries);
        const auto n = static_cast<std::uint32_t>(count) <= cap ? static_cast<std::uint32_t>(count) : cap;
        const char* base = static_cast<const char*>(entries) + apiMonde.enteteTableau();
        const DictKeyLayout layout{static_cast<std::size_t>(d.tailleEntree), d.offsetHash, d.offsetKey};
        CollectDictKeysMatching(base, n, layout, aRetirer, [&](void* key) {
            return apiInterface.panneauVisuel(key, nullptr) == panneauFerme;
        });
        for (void* key : aRetirer) {
            void* args[1] = {key};
            void* exception = nullptr;
            pointeurApi.appelle(d.methodeRemove, dict, args, &exception);
            if (!exception) ++totalRetires;
        }
    }
    return totalRetires;
}

std::uint32_t PurgeDictionnairesVisualElementDetachesSiPlanifie(std::uint64_t maintenantMs, bool immediat) {
    constexpr std::uint64_t INTERVALLE_BALAYAGE_MS = 60'000;
    constexpr std::uint64_t DELAI_GRACE_DETACHE_MS = 300'000;
    constexpr std::size_t MAX_EVICTIONS_PAR_PASSE = 256;
    constexpr std::size_t MAX_EVICTIONS_IMMEDIAT = 2048;
    if (GetCurrentThreadId() != mainThread || !apiStatiquesGeneriquesPrete || !apiInterfacePrete
        || !apiInterface.panneauVisuel || !apiMondePrete || !pointeurApiPret
        || apiStatiquesGeneriques.dictsVisualElementPv.empty()) {
        return 0;
    }
    const std::uint64_t maintenant = maintenantMs ? maintenantMs : GetTickCount64();
    if (!immediat) {
        if (prochainBalayagePvDetachesMs == 0) {
            prochainBalayagePvDetachesMs = maintenant + INTERVALLE_BALAYAGE_MS;
            return 0;
        }
        if (maintenant < prochainBalayagePvDetachesMs) return 0;
    }
    prochainBalayagePvDetachesMs = maintenant + INTERVALLE_BALAYAGE_MS;

    const auto& dicts = apiStatiquesGeneriques.dictsVisualElementPv;
    std::vector<void*> dictHandles(dicts.size(), nullptr);
    std::vector<std::vector<void*>> detachesParDict(dicts.size());
    std::vector<void*> tousDetaches;
    for (std::size_t i = 0; i < dicts.size(); ++i) {
        const auto& d = dicts[i];
        void* dict = nullptr;
        pointeurApi.litStatique(d.champ, &dict);
        if (!dict) continue;
        dictHandles[i] = dict;
        void* entries = nullptr;
        int count = 0;
        api.fieldGetValue(dict, d.champEntries, &entries);
        api.fieldGetValue(dict, d.champCount, &count);
        if (!entries || count <= 0) continue;
        const auto cap = apiMonde.tailleTableau(entries);
        const auto n = static_cast<std::uint32_t>(count) <= cap ? static_cast<std::uint32_t>(count) : cap;
        const char* base = static_cast<const char*>(entries) + apiMonde.enteteTableau();
        const DictKeyLayout layout{static_cast<std::size_t>(d.tailleEntree), d.offsetHash, d.offsetKey};
        CollectDictKeysMatching(base, n, layout, detachesParDict[i], [&](void* key) {
            return apiInterface.panneauVisuel(key, nullptr) == nullptr;
        });
        tousDetaches.insert(tousDetaches.end(), detachesParDict[i].begin(), detachesParDict[i].end());
    }

    std::vector<void*> aRetirer;
    suiviVisualElementsDetaches.ObserveAndSelectExpired(
        tousDetaches, maintenant, immediat ? 0ULL : DELAI_GRACE_DETACHE_MS,
        immediat ? MAX_EVICTIONS_IMMEDIAT : MAX_EVICTIONS_PAR_PASSE, aRetirer);
    if (aRetirer.empty()) return 0;

    std::uint32_t totalRetires = 0;
    for (std::size_t i = 0; i < dicts.size(); ++i) {
        if (!dictHandles[i] || detachesParDict[i].empty()) continue;
        const auto& d = dicts[i];
        for (void* key : detachesParDict[i]) {
            if (!std::binary_search(aRetirer.begin(), aRetirer.end(), key)) continue;
            void* args[1] = {key};
            void* exception = nullptr;
            pointeurApi.appelle(d.methodeRemove, dictHandles[i], args, &exception);
            if (!exception) ++totalRetires;
        }
    }
    if (totalRetires > 0) {
        char msg[128]{};
        _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                    "ui_cache=detached_purged removed=%u keys=%zu tracked=%zu",
                    totalRetires, aRetirer.size(), suiviVisualElementsDetaches.TrackedCount());
        LogVerbose(msg);
    }
    return totalRetires;
}

std::uint32_t PurgeCacheSpritesPvSiPlanifie(std::uint64_t maintenantMs, bool immediat) {
    constexpr std::uint64_t INTERVALLE_BALAYAGE_MS = 60'000;
    constexpr std::uint64_t DELAI_GRACE_SPRITE_MS = 300'000;
    constexpr std::size_t MAX_EVICTIONS_PAR_PASSE = 64;
    constexpr std::size_t MAX_EVICTIONS_IMMEDIAT = 512;
    constexpr std::size_t MAX_NOEUDS_UI = 65'536;

    const auto& cache = apiStatiquesGeneriques.cacheSpritesPv;
    const auto& insp = apiStatiquesGeneriques.inspecteurSprites;
    if (GetCurrentThreadId() != mainThread || !apiStatiquesGeneriquesPrete || !apiMondePrete
        || !pointeurApiPret || !apiFabriqueEntitesPrete || !apiFabriqueEntites.deballe
        || !cache.champ || !cache.methodeRemove || !insp.champVeChildren || !insp.styleDirectPret) {
        return 0;
    }
    const std::uint64_t maintenant = maintenantMs ? maintenantMs : GetTickCount64();
    if (!immediat) {
        if (prochainBalayageSpritesPvMs == 0) {
            prochainBalayageSpritesPvMs = maintenant + INTERVALLE_BALAYAGE_MS;
            return 0;
        }
        if (maintenant < prochainBalayageSpritesPvMs) return 0;
    }
    prochainBalayageSpritesPvMs = maintenant + INTERVALLE_BALAYAGE_MS;

    // Shrink the warm cache as account windows close.
    std::size_t sessionsActives = 0;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (sessionsPubliees[s].load(std::memory_order_acquire) != nullptr) ++sessionsActives;
    }
    if (sessionsActives == 0) sessionsActives = 1;
    const std::size_t plancherChaud = (std::min)(static_cast<std::size_t>(192), sessionsActives * 64);

    void* dict = nullptr;
    pointeurApi.litStatique(cache.champ, &dict);
    if (!dict) return 0;
    void* entries = nullptr;
    int count = 0;
    int freeCount = 0;
    api.fieldGetValue(dict, cache.champEntries, &entries);
    api.fieldGetValue(dict, cache.champCount, &count);
    if (cache.champFreeCount) api.fieldGetValue(dict, cache.champFreeCount, &freeCount);
    const int totalActifs = count - freeCount;
    if (!entries || count <= 0 || totalActifs <= static_cast<int>(plancherChaud)) {
        suiviSpritesPvInutilises.Reset();
        return 0;
    }

    std::vector<void*> documents;
    documents.reserve(MAX_SESSIONS);
    auto ajouteDocument = [&](void* doc) {
        if (!doc || !InstanceVivante(doc, apiSession.classeDocument)) return;
        if (std::find(documents.begin(), documents.end(), doc) == documents.end()) {
            documents.push_back(doc);
        }
    };
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (const auto* session = sessionsPubliees[s].load(std::memory_order_acquire)) {
            ajouteDocument(session->documentA);
            ajouteDocument(session->documentB);
        }
        ajouteDocument(amorcages[s].documentA);
        ajouteDocument(amorcages[s].documentB);
    }
    if (documents.empty() && apiAmorcagePrete && apiAmorcage.trouveObjet && apiAmorcage.tagInterfacePrimaire) {
        void* rootObj = apiAmorcage.trouveObjet(apiAmorcage.tagInterfacePrimaire(nullptr), nullptr);
        if (vueApi.isAlive(rootObj, nullptr)) {
            void* docType = TypeUnity(apiSession.classeDocument);
            if (docType) ajouteDocument(apiAmorcage.litComposant(rootObj, docType, nullptr));
        }
    }
    if (documents.empty()) return 0;

    // Hidden UI elements and keys retained in shared dictionaries can still reference sprites.
    std::vector<void*> spritesUtilises;
    spritesUtilises.reserve(512);
    std::size_t noeudsVisites = 0;
    for (void* doc : documents) {
        void* racine = apiMonde.racineDocument(doc, nullptr);
        if (!CollecteSpritesArbreUi(racine, insp, spritesUtilises, noeudsVisites, MAX_NOEUDS_UI)) {
            return 0;
        }
    }
    for (const auto& d : apiStatiquesGeneriques.dictsVisualElementPv) {
        void* veDict = nullptr;
        pointeurApi.litStatique(d.champ, &veDict);
        if (!veDict) continue;
        void* veEntries = nullptr;
        int veCount = 0;
        api.fieldGetValue(veDict, d.champEntries, &veEntries);
        api.fieldGetValue(veDict, d.champCount, &veCount);
        if (!veEntries || veCount <= 0) continue;
        const auto cap = apiMonde.tailleTableau(veEntries);
        const auto n = static_cast<std::uint32_t>(veCount) <= cap ? static_cast<std::uint32_t>(veCount) : cap;
        const char* base = static_cast<const char*>(veEntries) + apiMonde.enteteTableau();
        const auto stride = static_cast<std::size_t>(d.tailleEntree);
        for (std::uint32_t i = 0; i < n; ++i) {
            const char* elem = base + static_cast<std::size_t>(i) * stride;
            std::int32_t hashCode = -1;
            std::memcpy(&hashCode, elem + d.offsetHash, sizeof(hashCode));
            if (hashCode < 0) continue;
            void* ve = nullptr;
            std::memcpy(&ve, elem + d.offsetKey, sizeof(ve));
            if (ve) CollecteSpritesVisualElement(ve, insp, spritesUtilises);
        }
    }
    for (int s = 0; s < MAX_SESSIONS; ++s) {
        if (s == 0 || mondes[s].cree) {
            CollecteSpritesScene(rendusSessions[s].scene, insp, spritesUtilises);
        }
    }
    if (spritesUtilises.empty()) return 0;
    std::sort(spritesUtilises.begin(), spritesUtilises.end());
    spritesUtilises.erase(std::unique(spritesUtilises.begin(), spritesUtilises.end()), spritesUtilises.end());

    // Pending loads still own their cache entries.
    std::vector<std::wstring> clesEnCours;
    if (cache.hasKeyItem1) {
        std::wstring tmp;
        for (const auto& inflight : apiStatiquesGeneriques.dictsSpritesEnCoursPv) {
            void* infDict = nullptr;
            pointeurApi.litStatique(inflight.champ, &infDict);
            if (!infDict) continue;
            void* infEntries = nullptr;
            int infCount = 0;
            api.fieldGetValue(infDict, inflight.champEntries, &infEntries);
            api.fieldGetValue(infDict, inflight.champCount, &infCount);
            if (!infEntries || infCount <= 0) continue;
            const auto cap = apiMonde.tailleTableau(infEntries);
            const auto n = static_cast<std::uint32_t>(infCount) <= cap ? static_cast<std::uint32_t>(infCount) : cap;
            const char* base = static_cast<const char*>(infEntries) + apiMonde.enteteTableau();
            const auto stride = static_cast<std::size_t>(inflight.tailleEntree);
            for (std::uint32_t i = 0; i < n; ++i) {
                const char* elem = base + static_cast<std::size_t>(i) * stride;
                std::int32_t hashCode = -1;
                std::memcpy(&hashCode, elem + inflight.offsetHash, sizeof(hashCode));
                if (hashCode < 0) continue;
                void* strPtr = nullptr;
                std::memcpy(&strPtr, elem + inflight.offsetKey + cache.offsetKeyItem1, sizeof(strPtr));
                if (LitChaineIl2Cpp(strPtr, tmp)) clesEnCours.push_back(tmp);
            }
        }
        std::sort(clesEnCours.begin(), clesEnCours.end());
        clesEnCours.erase(std::unique(clesEnCours.begin(), clesEnCours.end()), clesEnCours.end());
    }

    // Multiple cache keys can refer to the same sprite.
    struct EntreeSpriteCandidate {
        alignas(8) std::uint8_t cle[32]{};
        void* sprite = nullptr;
    };
    const auto cap = apiMonde.tailleTableau(entries);
    const auto n = static_cast<std::uint32_t>(count) <= cap ? static_cast<std::uint32_t>(count) : cap;
    const char* base = static_cast<const char*>(entries) + apiMonde.enteteTableau();
    const auto stride = static_cast<std::size_t>(cache.tailleEntree);

    std::vector<void*> tousSpritesCache;
    tousSpritesCache.reserve(n);
    std::vector<EntreeSpriteCandidate> candidates;
    std::vector<void*> spritesInutilises;
    std::wstring tmpCle;
    for (std::uint32_t i = 0; i < n; ++i) {
        const char* elem = base + static_cast<std::size_t>(i) * stride;
        std::int32_t hashCode = -1;
        std::memcpy(&hashCode, elem + cache.offsetHash, sizeof(hashCode));
        if (hashCode < 0) continue;
        void* sprite = nullptr;
        std::memcpy(&sprite, elem + cache.offsetValue, sizeof(sprite));
        if (!sprite) continue;
        tousSpritesCache.push_back(sprite);
        if (std::binary_search(spritesUtilises.begin(), spritesUtilises.end(), sprite)) continue;
        if (!clesEnCours.empty() && cache.hasKeyItem1) {
            void* strPtr = nullptr;
            std::memcpy(&strPtr, elem + cache.offsetKey + cache.offsetKeyItem1, sizeof(strPtr));
            if (LitChaineIl2Cpp(strPtr, tmpCle)
                && std::binary_search(clesEnCours.begin(), clesEnCours.end(), tmpCle)) {
                continue;
            }
        }
        EntreeSpriteCandidate cand{};
        std::memcpy(cand.cle, elem + cache.offsetKey, static_cast<std::size_t>(cache.tailleCle));
        cand.sprite = sprite;
        candidates.push_back(cand);
        spritesInutilises.push_back(sprite);
    }

    std::vector<void*> aEvincer;
    suiviSpritesPvInutilises.ObserveAndSelectExpired(
        spritesInutilises, static_cast<std::size_t>(totalActifs), plancherChaud,
        maintenant, immediat ? 0ULL : DELAI_GRACE_SPRITE_MS,
        immediat ? MAX_EVICTIONS_IMMEDIAT : MAX_EVICTIONS_PAR_PASSE, aEvincer);
    if (aEvincer.empty()) return 0;

    std::sort(tousSpritesCache.begin(), tousSpritesCache.end());
    std::vector<std::pair<void*, std::uint32_t>> compteParSprite;
    for (void* sp : tousSpritesCache) {
        if (!compteParSprite.empty() && compteParSprite.back().first == sp) {
            ++compteParSprite.back().second;
        } else {
            compteParSprite.push_back({sp, 1u});
        }
    }

    std::uint32_t retires = 0;
    std::uint32_t liberes = 0;
    for (auto& cand : candidates) {
        if (!std::binary_search(aEvincer.begin(), aEvincer.end(), cand.sprite)) continue;
        void* args[1] = {cand.cle};
        void* exception = nullptr;
        void* resObj = pointeurApi.appelle(cache.methodeRemove, dict, args, &exception);
        bool supprime = false;
        if (!exception && resObj) {
            if (const void* unboxed = apiFabriqueEntites.deballe(resObj)) {
                supprime = (*static_cast<const std::uint8_t*>(unboxed) != 0);
            }
        }
        if (!supprime) continue;
        ++retires;
        auto it = std::lower_bound(compteParSprite.begin(), compteParSprite.end(), cand.sprite,
            [](const auto& pair, void* target) { return pair.first < target; });
        if (it != compteParSprite.end() && it->first == cand.sprite && it->second > 0) {
            --it->second;
            if (it->second == 0 && LibereHandleAddressables(cand.sprite)) {
                ++liberes;
            }
        }
    }

    if (retires > 0) {
        char msg[160]{};
        _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                    "ui_cache=sprites_purged removed=%u released=%u remaining=%d tracked=%zu active=%zu",
                    retires, liberes, totalActifs - static_cast<int>(retires),
                    suiviSpritesPvInutilises.TrackedCount(), spritesUtilises.size());
        LogVerbose(msg);
    }
    return retires;
}

bool PrepareStatiquesGeneriques(int s) {
    if (!EstSessionSecondaire(s)) return false;
    if (statiquesGeneriquesRefs[s]) return true;
    if (!apiStatiquesGeneriquesPrete || !apiCompositionVuePrete || !apiFabriqueEntitesPrete) return false;
    auto& etat = apiStatiquesGeneriques;
    const size_t nbRefs = etat.refs.size() > 0 ? etat.refs.size() : 1;
    if (!statiquesGeneriquesRefs[0]) {
        for (void* classe : etat.classes) {
            pointeurApi.initialiseClasse(classe);
        }
        void* tableauA = apiCompositionVue.alloueTableau(apiFabriqueEntites.classeObjet, nbRefs);
        statiquesGeneriquesRefs[0] = tableauA ? vueApi.keep(tableauA, false) : nullptr;
        if (!statiquesGeneriquesRefs[0]) return false;
        // Preserve static constructor defaults, including sentinel values, for each new session.
        for (auto& v : etat.vals) {
            v.defaut = {};
            pointeurApi.litStatique(v.champ, v.defaut.data());
            v.valeurs[0] = v.defaut;
        }
        statiquesGeneriquesActif = 0;
    }
    void* tableauS = apiCompositionVue.alloueTableau(apiFabriqueEntites.classeObjet, nbRefs);
    statiquesGeneriquesRefs[s] = tableauS ? vueApi.keep(tableauS, false) : nullptr;
    if (!statiquesGeneriquesRefs[s]) return false;

    void** refsS = DonneesReferencesFabrique(tableauS);
    // While another view is active, the host's collection references live in its saved slot.
    void** refsA = statiquesGeneriquesActif != 0
        ? DonneesReferencesFabrique(vueApi.target(statiquesGeneriquesRefs[0])) : nullptr;
    size_t nbConstructeurs = 0;
    for (size_t i = 0; i < etat.refs.size(); ++i) {
        const auto& entree = etat.refs[i];
        void* valeurA = nullptr;
        if (refsA) {
            valeurA = refsA[i];
        } else {
            pointeurApi.litStatique(entree.champ, &valeurA);
        }
        const bool doitAllouer = entree.allouePourB
            || (valeurA != nullptr && EstCollectionConstructible(entree.classeType));
        if (!doitAllouer) continue;
        const void* ctor = entree.classeType ? vueApi.method(entree.classeType, ".ctor", 0) : nullptr;
        void* objet = ctor ? pointeurApi.alloueObjet(entree.classeType) : nullptr;
        void* exception = nullptr;
        if (objet) pointeurApi.appelle(ctor, objet, nullptr, &exception);
        if (objet && !exception) {
            apiCompositionVue.ecritElement(tableauS, &refsS[i], objet);
            ++nbConstructeurs;
        }
        if (entree.seedActionBarLines && (!objet || exception || !SeedActionBarLines(entree.classeType, objet))) {
            LibereStatiquesGeneriques(s);
            static bool reported = false;
            if (!reported) {
                reported = true;
                Log("statics=action_bar_lines_init_failed");
            }
            return false;
        }
    }
    for (auto& v : etat.vals) {
        v.valeurs[s] = v.defaut;
    }
    char message[160]{};
    _snprintf_s(message, sizeof(message), _TRUNCATE,
                "statics=session_isolated session=%c refs=%zu vals=%zu ctors=%zu",
                LettreSession(s), etat.refs.size(), etat.vals.size(), nbConstructeurs);
    LogVerbose(message);
    return true;
}

void ChangeStatiquesGeneriques(int compte) {
    if (!EstSessionValide(compte) || !statiquesGeneriquesRefs[0] || !statiquesGeneriquesRefs[compte]
        || compte == statiquesGeneriquesActif) return;
    auto& etat = apiStatiquesGeneriques;
    void* tableauSortie = vueApi.target(statiquesGeneriquesRefs[statiquesGeneriquesActif]);
    void** refsSortie = DonneesReferencesFabrique(tableauSortie);
    void** refsEntree = DonneesReferencesFabrique(vueApi.target(statiquesGeneriquesRefs[compte]));
    for (size_t i = 0; i < etat.refs.size(); ++i) {
        void* champ = etat.refs[i].champ;
        void* valeur = nullptr;
        pointeurApi.litStatique(champ, &valeur);
        // Avoid crossing the Unity API for identical references, including shared nulls.
        if (refsSortie[i] != valeur) {
            apiCompositionVue.ecritElement(tableauSortie, &refsSortie[i], valeur);
        }
        if (refsEntree[i] != valeur) {
            apiInterface.ecritStatique(champ, refsEntree[i]);
        }
    }
    for (auto& v : etat.vals) {
        auto& sortie = v.valeurs[statiquesGeneriquesActif];
        pointeurApi.litStatique(v.champ, sortie.data());
        if (sortie == v.valeurs[compte]) continue;
        auto tampon = v.valeurs[compte];
        apiInterface.ecritStatique(v.champ, tampon.data());
    }
    statiquesGeneriquesActif = compte;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
