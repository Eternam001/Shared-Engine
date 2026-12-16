#include "ui_state.h"
#include "session_state.h"
#include "session_cleanup_policy.h"
#include "options_state.h"
#include "presentation/view_state.h"
#include "presentation/renderers/gdi_presenter.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "view_bindings.h"

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void AppelFocusApplicationCompositeur(void* compositeur, bool aLeFocus, const void* original, const void* methode) {
    if (GetCurrentThreadId() == mainThread && !aLeFocus) {
        const int focusS = SessionFenetrePremierPlan();
        if (EstSessionSecondaire(focusS)) {
            static bool journalise = false;
            if (!journalise) {
                journalise = true;
                LogVerbose("view=unity_focus_loss_ignored");
            }
            if (compositeur && compositeur == amorcages[focusS].compositeur) {
                reinterpret_cast<void (*)(void*, bool, const void*)>(original)(compositeur, true, methode);
            }
            return;
        }
    }
    reinterpret_cast<void (*)(void*, bool, const void*)>(original)(compositeur, aLeFocus, methode);
}


void AppelAutomatePopupQuantite(void* automate, bool positionnement, const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !MondeSecondaireActif() || !apiInstancesVuesPrete || !automate) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        return;
    }
    // QuantityPopup stores <>4__this at +0x18 in UpdateUiPosition and +0x10 in TryFocusInputQuantityField.
    void* popup = nullptr;
    std::memcpy(&popup, static_cast<const char*>(automate) + (positionnement ? 0x18 : 0x10), sizeof(popup));
    const int sPopup = popup ? SessionParentDeVue(popup) : 0;
    if (!EstSessionSecondaire(sPopup)) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        return;
    }
    const auto avant = EntreContexteVisuel(sPopup);
    EtatSourisUnity etatSourisAvant{};
    bool positionTemporaire = false;
    if (positionnement) {
        Coordonnees3 pos{};
        if (PositionFenetreSession(sPopup, pos)) {
            positionTemporaire = AppliquePositionSourisTemporaire(sPopup, {pos.x, pos.y}, etatSourisAvant);
        }
    }
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        if (!popupQuantiteBObservee) {
            popupQuantiteBObservee = true;
            LogVerbose("ui=quantity_popup_positioned");
        }
    } __finally {
        if (positionTemporaire) RestaureEtatSouris(sPopup, etatSourisAvant);
        QuitteContexteVisuel(avant);
    }
}


std::uintptr_t AppelRacineDragAndDrop(void* manipulateur, const void* original, const void* methode) {
    if (GetCurrentThreadId() == mainThread && apiCartePrete && apiMondePrete && manipulateur
        && api.objectGetClass(manipulateur) == apiCarte.classeDragAndDrop) {
        void* bus = nullptr;
        api.fieldGetValue(manipulateur, apiCarte.champBusDragAndDrop, &bus);
        const int s = SessionDuBusVisuel(bus);
        if (EstSessionSecondaire(s)) {
            if (const auto* session = sessionsPubliees[s].load(std::memory_order_acquire);
                session && InstanceVivante(session->documentB, apiSession.classeDocument)) {
                if (void* racine = apiMonde.racineDocument(session->documentB, nullptr)) {
                    if (!dragObjetBObserve) {
                        dragObjetBObserve = true;
                        LogVerbose("ui=drag_root_isolated");
                    }
                    return reinterpret_cast<std::uintptr_t>(racine);
                }
            }
        }
    }
    return reinterpret_cast<std::uintptr_t (*)(const void*)>(original)(methode);
}


std::uintptr_t AppelRacineMenuContextuel(void* service, const void* original, const void* methode) {
    if (GetCurrentThreadId() == mainThread && apiCartePrete && apiMondePrete && service
        && api.objectGetClass(service) == apiCarte.classeMenuContextuel) {
        void* cellules = nullptr;
        api.fieldGetValue(service, apiCarte.champCellulesMenuContextuel, &cellules);
        const int s = cellules ? SessionDuServiceCarte(apiCarte.cellules, cellules) : 0;
        if (EstSessionSecondaire(s)) {
            if (const auto* session = sessionsPubliees[s].load(std::memory_order_acquire);
                session && InstanceVivante(session->documentB, apiSession.classeDocument)) {
                if (void* racine = apiMonde.racineDocument(session->documentB, nullptr)) {
                    if (!menuContextuelBObserve) {
                        menuContextuelBObserve = true;
                        LogVerbose("ui=context_menu_root_isolated");
                    }
                    return reinterpret_cast<std::uintptr_t>(racine);
                }
            }
        }
    }
    return reinterpret_cast<std::uintptr_t (*)(const void*)>(original)(methode);
}


void AppelAutomateDragCarteUi(void* automate, const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !MondeSecondaireActif() || !apiCartePrete || !apiInterfacePrete || !automate) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        return;
    }
    // Unboxed fhw.<OnMouseDrag>d__192 stores <>4__this at +0x10.
    void* carteUi = nullptr;
    std::memcpy(&carteUi, static_cast<const char*>(automate) + 0x10, sizeof(carteUi));
    int sCarte = 0;
    // Both the map and minimap derive from fhw. An exact class check would route
    // the next drag update to the host's mouse.
    bool estCarteUi = false;
    for (void* type = carteUi ? api.objectGetClass(carteUi) : nullptr; type; type = api.classGetParent(type)) {
        if (type == apiCarte.classeCarteUiFhw) {
            estCarteUi = true;
            break;
        }
    }
    if (estCarteUi) {
        void* element = nullptr;
        if (apiCarte.champElementDragCarteUiFhw) {
            api.fieldGetValue(carteUi, apiCarte.champElementDragCarteUiFhw, &element);
        }
        if (!element) api.fieldGetValue(carteUi, apiCarte.champElementCarteUiFhw, &element);
        void* panneau = element && apiInterface.panneauVisuel ? apiInterface.panneauVisuel(element, nullptr) : nullptr;
        if (panneau) sCarte = SessionDuPanneau(panneau);
    }
    if (!EstSessionSecondaire(sCarte)) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        return;
    }
    const auto avant = EntreContexteVisuel(sCarte);
    EtatSourisUnity etatSourisAvant{};
    bool sourisTemporaire = false;
    Coordonnees3 pos{};
    if (PositionFenetreSession(sCarte, pos)) {
        sourisTemporaire = AppliqueEtatSourisTemporaire(
            sCarte, {pos.x, pos.y}, static_cast<std::uint16_t>(vues[sCarte].boutonsWin32), etatSourisAvant);
    } else if (vues[sCarte].window) {
        sourisTemporaire = AppliqueEtatSourisTemporaire(
            sCarte, {vues[sCarte].dernierePositionWin32.x, HauteurVue(sCarte) - 1.0f - vues[sCarte].dernierePositionWin32.y},
            static_cast<std::uint16_t>(vues[sCarte].boutonsWin32), etatSourisAvant);
    }
    __try {
        if (!dragCarteUiBObserve) {
            dragCarteUiBObserve = true;
            LogVerbose("ui=map_drag_isolated");
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
    } __finally {
        if (sourisTemporaire) RestaureEtatSouris(sCarte, etatSourisAvant);
        QuitteContexteVisuel(avant);
    }
}


void AppelAutomateColorPicker(void* automate, const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !apiInterfacePrete || !apiMondePrete || !automate) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        return;
    }
    // Unboxed ColorPicker.<UpdateMousePosition>d__19 stores <>4__this at +0x10.
    // The loop awaits UniTask.NextFrame() outside any session context, then polls
    // Mouse.current.leftButton.isPressed, Mouse.current.position, and Screen.width/height.
    void* colorPicker = nullptr;
    std::memcpy(&colorPicker, static_cast<const char*>(automate) + 0x10, sizeof(colorPicker));
    void* panneau = (colorPicker && EstElementVisuel(colorPicker) && apiInterface.panneauVisuel)
        ? apiInterface.panneauVisuel(colorPicker, nullptr) : nullptr;
    const int s = panneau ? SessionDuPanneau(panneau) : 0;
    if (!EstSessionSecondaire(s)) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        return;
    }
    const auto avant = EntreContexteVisuel(s);
    EtatSourisUnity etatSourisAvant{};
    bool sourisTemporaire = false;
    Coordonnees3 pos{};
    if (PositionFenetreSession(s, pos)) {
        sourisTemporaire = AppliqueEtatSourisTemporaire(
            s, {pos.x, pos.y}, static_cast<std::uint16_t>(vues[s].boutonsWin32), etatSourisAvant);
    } else if (vues[s].window) {
        sourisTemporaire = AppliqueEtatSourisTemporaire(
            s, {vues[s].dernierePositionWin32.x, HauteurVue(s) - 1.0f - vues[s].dernierePositionWin32.y},
            static_cast<std::uint16_t>(vues[s].boutonsWin32), etatSourisAvant);
    }
    __try {
        static bool colorPickerBObserve = false;
        if (!colorPickerBObserve) {
            colorPickerBObserve = true;
            LogVerbose("ui=color_picker_isolated");
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
    } __finally {
        if (sourisTemporaire) RestaureEtatSouris(s, etatSourisAvant);
        QuitteContexteVisuel(avant);
    }
}


void AppelAutomateFocusMenuContextuel(void* automate, const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !MondeSecondaireActif() || !apiInterfacePrete || !automate) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        return;
    }
    // DofusContextualMenuRoot.<ConsoleBackInteractive>d__60 stores <>4__this at +0x10.
    void* menuRoot = nullptr;
    std::memcpy(&menuRoot, static_cast<const char*>(automate) + 0x10, sizeof(menuRoot));
    void* panneau = menuRoot && apiInterface.panneauVisuel ? apiInterface.panneauVisuel(menuRoot, nullptr) : nullptr;
    const int session = panneau ? SessionDuPanneau(panneau) : SESSION_INDETERMINEE;
    const auto avant = EntreContexteVisuel(session);
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelAutomateVue(void* automate, AppelSession appel, const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !MondeSecondaireActif() || !apiInstancesVuesPrete || !automate) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        return;
    }
    // In 3.7.14.18, RefreshDisplayLater, ShopUi and four OptionTabUi tasks store
    // the view at +0x10. OptionTabUi.<OnSelectCategory>d__60 uses +0x18.
    const size_t offset = appel == AppelSession::AutomateOngletOptions18 ? 0x18 : 0x10;
    void* vue = nullptr;
    std::memcpy(&vue, static_cast<const char*>(automate) + offset, sizeof(vue));
    if (appel == AppelSession::AutomateInfobulleCours && vue) {
        // MarketPrice+f stores the chart view in <>4__this at +0x10.
        std::memcpy(&vue, static_cast<const char*>(vue) + 0x10, sizeof(vue));
    }
    const int session = vue ? SessionParentDeVue(vue) : SESSION_INDETERMINEE;
    const auto avant = EntreContexteVisuel(session);
    __try {
        if (appel == AppelSession::AutomateViePersonnage && EstSessionSecondaire(session) && !viePersonnageBObservee) {
            viePersonnageBObservee = true;
            LogVerbose("ui=hp_refresh_isolated");
        }
        if (appel == AppelSession::AutomatePageBoutique && EstSessionSecondaire(session) && !pageBoutiqueBObservee) {
            pageBoutiqueBObservee = true;
            LogVerbose("ui=shop_page_isolated");
        }
        if ((appel == AppelSession::AutomateOngletOptions10 || appel == AppelSession::AutomateOngletOptions18)
            && EstSessionSecondaire(session) && !ongletOptionsBObserve) {
            ongletOptionsBObserve = true;
            LogVerbose("options=tab_isolated");
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelFlouPanneau(void* panneau, const void* original, const void* methode) {
    // The shared EventSystem and other panels can call Blur on this panel.
    // Only its own window should trigger FocusOut and close its context menus.
    if (panneau && GetCurrentThreadId() == mainThread && pointeurApiPret) {
        const int s = SessionDuPanneau(panneau);
        if (EstSessionSecondaire(s) && vues[s].window && sessionVisuelle != s) {
            if (!flouPanneauBIgnoreObserve) {
                flouPanneauBIgnoreObserve = true;
                LogVerbose("ui=out_of_context_panel_blur_ignored");
            }
            return;
        }
    }
    reinterpret_cast<void (*)(void*, const void*)>(original)(panneau, methode);
}


std::uintptr_t AppelFenetreSessionHwnd(const void* original, const void* methode) {
    // EnumThreadWindows returns every view on the Unity thread in Z order.
    // Resolve the owner explicitly so titles, icons and notifications reach the right window.
    if (GetCurrentThreadId() == mainThread) {
        if (EstSessionSecondaire(sessionVisuelle) && vues[sessionVisuelle].window) {
            if (!fenetreHwndBObservee) {
                fenetreHwndBObservee = true;
                LogVerbose("view=window_hwnd_isolated");
            }
            return reinterpret_cast<std::uintptr_t>(vues[sessionVisuelle].window);
        }
        if (fenetrePrincipaleUnity && NombreFenetresActives() > 1) {
            return reinterpret_cast<std::uintptr_t>(fenetrePrincipaleUnity);
        }
    }
    return reinterpret_cast<std::uintptr_t (*)(const void*)>(original)(methode);
}


void AppelTitreFenetreEyb(void* service, void* titre, const void* original, const void* methode) {
    int session = SESSION_INDETERMINEE;
    if (GetCurrentThreadId() == mainThread && apiCartePrete && apiInterfacePrete && service
        && api.objectGetClass(service) == apiCarte.classeTitreEyb) {
        void* bus = nullptr;
        api.fieldGetValue(service, apiCarte.champBusTitreEyb, &bus);
        session = SessionDuBusVisuel(bus);
    }
    const auto avant = EntreContexteVisuel(session);
    __try {
        reinterpret_cast<void (*)(void*, void*, const void*)>(original)(service, titre, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelAutomateIconeFenetreEyb(void* automate, const void* original, const void* methode) {
    int session = SESSION_INDETERMINEE;
    if (GetCurrentThreadId() == mainThread && apiCartePrete && apiInterfacePrete && automate) {
        // Unboxed ReApplyIconLatter stores <>4__this at +0x10.
        void* service = nullptr;
        std::memcpy(&service, static_cast<const char*>(automate) + 0x10, sizeof(service));
        if (service && api.objectGetClass(service) == apiCarte.classeTitreEyb) {
            void* bus = nullptr;
            api.fieldGetValue(service, apiCarte.champBusTitreEyb, &bus);
            session = SessionDuBusVisuel(bus);
        }
    }
    const auto avant = EntreContexteVisuel(session);
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelInitialiseServiceTextesExu(void* automate, const void* original, const void* methode) {
    // Floating text initialization creates its container in the active scene.
    // The receiver is at +0x18 unboxed and +0x28 boxed.
    reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
    if (GetCurrentThreadId() != mainThread || !MondeSecondaireActif() || !apiCartePrete || !apiMondePrete || !automate) {
        return;
    }
    void* service = nullptr;
    std::memcpy(&service, static_cast<const char*>(automate) + 0x18, sizeof(service));
    if (!service) return;
    int sTrouvee = 0;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (exuSecondaires[s] && service == vueApi.target(exuSecondaires[s])) {
            sTrouvee = s;
            break;
        }
    }
    if (!EstSessionSecondaire(sTrouvee)) return;
    void* parentTf = nullptr;
    api.fieldGetValue(service, apiCarte.champParentTextesExu, &parentTf);
    if (!vueApi.isAlive(parentTf, nullptr)) return;
    void* obj = apiMonde.objetComposant(parentTf, nullptr);
    if (vueApi.isAlive(obj, nullptr) && apiMonde.sceneObjet(obj, nullptr) != rendusSessions[sTrouvee].scene) {
        RattacheRacineCarte(sTrouvee, obj);
        if (!textesFlottantsBObserves) {
            textesFlottantsBObserves = true;
            LogVerbose("world=floating_texts_isolated");
        }
    }
}


void AppelMetAJourPostProcess(void* parametres, const void* original, const void* methode) {
    // Replaying shader globals before RenderCameraStack must leave VolumeProfile effects intact.
    if (rejeuGlobalesShaderEnCours) {
        return;
    }
    if (GetCurrentThreadId() == mainThread && MondeSecondaireActif() && apiCartePrete
        && EstSessionValide(sessionVisuelle)) {
        // Capture the refraction flag at +0x19 before the effects controller resets it.
        void* ue = rendusSessions[sessionVisuelle].proprietaireCarte
            ? vueApi.target(rendusSessions[sessionVisuelle].proprietaireCarte) : nullptr;
        void* tu = nullptr;
        if (ue && apiCarte.champTuRenduUe) api.fieldGetValue(ue, apiCarte.champTuRenduUe, &tu);
        if (tu && apiCarte.champRefractionTu) {
            std::uint8_t flag = 0;
            api.fieldGetValue(tu, apiCarte.champRefractionTu, &flag);
            drapeauRefractionTu[sessionVisuelle] = flag;
        }
    }
    reinterpret_cast<void (*)(void*, const void*)>(original)(parametres, methode);
    if (GetCurrentThreadId() == mainThread && MondeSecondaireActif()) {
        derniereSessionGlobalesShader = -1;
    }
}


void AppelGardeTexturesGlobalesTu(void* dict, void* tu, const void* original, const void* methode) {
    // The map loader reuses its wind and wave dictionaries. Keep the populated ones
    // in the session snapshot and give the loader empty replacements to avoid duplicate keys.
    if (MondeSecondaireActif() && GetCurrentThreadId() == mainThread && dict && tu && apiCartePrete && pointeurApiPret) {
        int idx = -1;
        for (int i = 0; i < MAX_SESSIONS; ++i) {
            void* ue = rendusSessions[i].proprietaireCarte
                ? vueApi.target(rendusSessions[i].proprietaireCarte) : nullptr;
            void* tuSession = nullptr;
            if (ue) api.fieldGetValue(ue, apiCarte.champTuRenduUe, &tuSession);
            if (tuSession == tu) {
                idx = i;
                break;
            }
        }
        if (idx < 0 && EstSessionValide(sessionVisuelle)) {
            idx = sessionVisuelle;
        }
        void* dictVent = nullptr;
        void* dictVagues = nullptr;
        api.fieldGetValue(tu, apiCarte.champDictVentTu, &dictVent);
        api.fieldGetValue(tu, apiCarte.champDictVaguesTu, &dictVagues);
        void* champDict = dict == dictVent ? apiCarte.champDictVentTu
            : (dict == dictVagues ? apiCarte.champDictVaguesTu : nullptr);
        if (idx >= 0 && champDict) {
            void* nouveauDict = pointeurApi.alloueObjet(apiCarte.classeDictTexTu);
            void* exc = nullptr;
            if (nouveauDict) {
                pointeurApi.appelle(apiCarte.ctorDictTexTu, nouveauDict, nullptr, &exc);
            }
            if (nouveauDict && !exc) {
                void* snap = snapshotTuGlobales[idx] ? vueApi.target(snapshotTuGlobales[idx]) : nullptr;
                if (!snap) {
                    snap = pointeurApi.alloueObjet(apiCarte.classeTu);
                    if (snap) {
                        if (snapshotTuGlobales[idx]) vueApi.release(snapshotTuGlobales[idx]);
                        snapshotTuGlobales[idx] = vueApi.keep(snap, false);
                    }
                }
                if (snap) {
                    // Copy only value fields for wind, waves, noise and flags using IL2CPP metadata.
                    for (const auto& cv : apiCarte.champsValeurTu) {
                        std::memcpy(static_cast<char*>(snap) + cv.offset,
                                    static_cast<const char*>(tu) + cv.offset, cv.taille);
                    }
                    if (apiCarte.champRefractionTu && apiAmorcagePrete) {
                        std::uint8_t flag = drapeauRefractionTu[idx];
                        apiAmorcage.ecritChamp(snap, apiCarte.champRefractionTu, &flag);
                    }
                    void* texBruit = nullptr;
                    void* postProc = nullptr;
                    api.fieldGetValue(tu, apiCarte.champTexBruitTu, &texBruit);
                    api.fieldGetValue(tu, apiCarte.champPostProcessTu, &postProc);
                    apiAmorcage.ecritReference(snap, apiCarte.champTexBruitTu, texBruit);
                    apiAmorcage.ecritReference(snap, apiCarte.champPostProcessTu, postProc);
                    apiAmorcage.ecritReference(snap, champDict, dict);
                    apiAmorcage.ecritReference(tu, champDict, nouveauDict);
                    derniereSessionGlobalesShader = -1;
                    return;
                }
            }
        }
    }
    reinterpret_cast<void (*)(void*, const void*)>(original)(dict, methode);
}


std::uintptr_t AppelRecupereTexteFlottantExu(void* service, const void* original, const void* methode) {
    // Both new and pooled text elements need the owning session's layer and parent scene.
    void* element = reinterpret_cast<void* (*)(void*, const void*)>(original)(service, methode);
    if (GetCurrentThreadId() == mainThread && MondeSecondaireActif() && apiCartePrete && apiMondePrete && service) {
        int sTrouvee = 0;
        for (int s = 1; s < MAX_SESSIONS; ++s) {
            if (exuSecondaires[s] && service == vueApi.target(exuSecondaires[s])) {
                sTrouvee = s;
                break;
            }
        }
        if (EstSessionSecondaire(sTrouvee)) {
            void* parentTf = nullptr;
            api.fieldGetValue(service, apiCarte.champParentTextesExu, &parentTf);
            if (vueApi.isAlive(parentTf, nullptr)) {
                void* objParent = apiMonde.objetComposant(parentTf, nullptr);
                if (vueApi.isAlive(objParent, nullptr)
                    && apiMonde.sceneObjet(objParent, nullptr) != rendusSessions[sTrouvee].scene) {
                    RattacheRacineCarte(sTrouvee, objParent);
                }
            }
            if (vueApi.isAlive(element, nullptr)) {
                void* obj = apiMonde.objetComposant(element, nullptr);
                if (vueApi.isAlive(obj, nullptr)) {
                    if (apiMonde.sceneObjet(obj, nullptr) != rendusSessions[sTrouvee].scene) {
                        RattacheRacineCarte(sTrouvee, obj);
                    } else {
                        AppliqueCoucheArbre(obj, CoucheSession(sTrouvee));
                    }
                    if (!textesFlottantsBObserves) {
                        textesFlottantsBObserves = true;
                        LogVerbose("world=floating_texts_isolated");
                    }
                }
            }
        }
    }
    return reinterpret_cast<std::uintptr_t>(element);
}


void AppelAjouteComposantTexteStyle(void* element, const void* original, const void* methode) {
    // AddTextComponent creates child SpriteRenderers that also need the session layer.
    reinterpret_cast<void (*)(void*, const void*)>(original)(element, methode);
    if (GetCurrentThreadId() == mainThread && MondeSecondaireActif() && apiMondePrete && vueApi.isAlive(element, nullptr)) {
        void* obj = apiMonde.objetComposant(element, nullptr);
        if (vueApi.isAlive(obj, nullptr)) {
            const int s = SessionDeScene(apiMonde.sceneObjet(obj, nullptr));
            if (EstSessionSecondaire(s)) {
                AppliqueCoucheArbre(obj, CoucheSession(s));
            }
        }
    }
}


void AppelResetConsoleDebugEob(void* service, const void* original, const void* methode) {
    // Only the host owns QuantumConsole (+0x48). Resetting a missing console during
    // a server switch would abort the remaining service resets.
    if (!service) return;
    if (GetCurrentThreadId() == mainThread && MondeSecondaireActif()) {
        void* bus = nullptr;
        void* console = nullptr;
        std::memcpy(&bus, static_cast<const char*>(service) + 0x10, sizeof(bus));
        std::memcpy(&console, static_cast<const char*>(service) + 0x48, sizeof(console));
        const int s = bus ? SessionDuBusVisuel(bus) : SESSION_INDETERMINEE;
        if (!console || EstSessionSecondaire(s)) {
            static bool resetIgnoreJournalise = false;
            if (!resetIgnoreJournalise) {
                resetIgnoreJournalise = true;
                LogVerbose("session=debug_console_reset_skipped");
            }
            return;
        }
    }
    reinterpret_cast<void (*)(void*, const void*)>(original)(service, methode);
}


namespace {

void NettoieIconesEwmAvantReset(void* service) {
    if (!service || !viewBindings.initialized || !apiMondePrete
        || !viewBindings.champDraiEwm || !viewBindings.champDraiEntries || !viewBindings.champDraiCount
        || viewBindings.tailleEntreeDrai <= 0 || !viewBindings.removeIconEntityEwm) {
        return;
    }
    void* dict = nullptr;
    api.fieldGetValue(service, viewBindings.champDraiEwm, &dict);
    if (!dict) return;
    void* entries = nullptr;
    std::int32_t count = 0;
    api.fieldGetValue(dict, viewBindings.champDraiEntries, &entries);
    api.fieldGetValue(dict, viewBindings.champDraiCount, &count);
    if (!entries || count <= 0) return;
    const std::uint32_t cap = apiMonde.tailleTableau(entries);
    const std::uint32_t limite = (static_cast<std::uint32_t>(count) < cap)
        ? static_cast<std::uint32_t>(count) : cap;
    if (limite == 0) return;
    std::vector<std::int64_t> ids;
    ids.reserve(static_cast<size_t>(limite));
    const char* base = static_cast<const char*>(entries) + apiMonde.enteteTableau();
    for (std::uint32_t i = 0; i < limite; ++i) {
        const char* e = base + static_cast<size_t>(i) * static_cast<size_t>(viewBindings.tailleEntreeDrai);
        std::int32_t hash = -1;
        std::memcpy(&hash, e + viewBindings.offsetHashDrai, sizeof(hash));
        if (hash < 0) continue;
        std::int64_t id = 0;
        std::memcpy(&id, e + viewBindings.offsetKeyDrai, sizeof(id));
        ids.push_back(id);
    }
    for (const std::int64_t id : ids) {
        viewBindings.removeIconEntityEwm(service, id, nullptr);
    }
    if (!ids.empty() && !resetIconesEwmObserve) {
        resetIconesEwmObserve = true;
        LogVerbose("world=entity_icons_reset_active");
    }
}

} // namespace


void AppelResetIconesEwm(void* service, const void* original, const void* methode) {
    // Detach child icons before pooling containers so old aggression markers cannot reappear.
    int s = SESSION_INDETERMINEE;
    if (GetCurrentThreadId() == mainThread && apiCartePrete && service) {
        const int sec = SessionProprietaireSecondaire(service, apiCarte.champBusIconesEwm);
        s = EstSessionSecondaire(sec) ? sec : 0;
    }
    const auto avant = EntreContexteVisuel(s);
    __try {
        if (GetCurrentThreadId() == mainThread) {
            NettoieIconesEwmAvantReset(service);
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(service, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


std::uintptr_t AppelCreeConteneurIconeEntite(void* parent, const void* original, const void* methode) {
    void* conteneur = reinterpret_cast<void* (*)(void*, const void*)>(original)(parent, methode);
    if (conteneur && parent && GetCurrentThreadId() == mainThread && MondeSecondaireActif() && apiMondePrete) {
        void* objParent = apiMonde.objetComposant(parent, nullptr);
        if (vueApi.isAlive(objParent, nullptr)) {
            const int s = SessionDeScene(apiMonde.sceneObjet(objParent, nullptr));
            if (EstSessionSecondaire(s)) {
                void* objConteneur = apiMonde.objetComposant(conteneur, nullptr);
                if (vueApi.isAlive(objConteneur, nullptr)) {
                    AppliqueCoucheArbre(objConteneur, CoucheSession(s));
                }
            }
        }
    }
    return reinterpret_cast<std::uintptr_t>(conteneur);
}


void AppelAutomateServiceBus(void* automate, AppelSession appel, const void* original, const void* methode) {
    int session = SESSION_INDETERMINEE;
    const bool autoriseSansMonde = appel == AppelSession::AutomateSpellListUpdate;
    if (GetCurrentThreadId() == mainThread && (MondeSecondaireActif() || autoriseSansMonde)
        && viewBindings.initialized && automate) {
        size_t offset = 0x10;
        void* champBus = nullptr;
        void** cacheChampBus = nullptr;
        switch (appel) {
        case AppelSession::AutomateModeCreatureExt:
            offset = 0x10;
            champBus = viewBindings.champBusExt;
            break;
        case AppelSession::AutomateModeCreatureExt18:
            offset = 0x18;
            champBus = viewBindings.champBusExt;
            break;
        case AppelSession::AutomateZoomCreatureExq:
            offset = 0x10;
            champBus = viewBindings.champBusExt;
            break;
        case AppelSession::AutomateCacheCombatFxw10:
            offset = 0x10;
            champBus = viewBindings.champBusFxw;
            break;
        case AppelSession::AutomateCacheCombatFxw18:
            offset = 0x18;
            champBus = viewBindings.champBusFxw;
            break;
        case AppelSession::AutomateInfobulleCombatFyu:
            offset = 0x10;
            champBus = viewBindings.champBusFyu;
            break;
        case AppelSession::AutomateSpellListUpdate:
            offset = 0x10;
            champBus = viewBindings.champBusSpellList;
            cacheChampBus = &viewBindings.champBusSpellList;
            break;
        case AppelSession::AutomateZoneDeplacementCombat:
            offset = 0x10;
            champBus = viewBindings.champBusZoneDeplacement;
            cacheChampBus = &viewBindings.champBusZoneDeplacement;
            break;
        default:
            break;
        }
        void* service = nullptr;
        std::memcpy(&service, static_cast<const char*>(automate) + offset, sizeof(service));
        if (appel == AppelSession::AutomateZoomCreatureExq) {
            // exq.<RefreshAfterZoom>d__13 stores exq at +0x10, and exq stores the creature mode service at +0x10.
            void* serviceCreature = nullptr;
            if (service) {
                std::memcpy(&serviceCreature, static_cast<const char*>(service) + 0x10, sizeof(serviceCreature));
            }
            service = (serviceCreature && viewBindings.classeExt
                       && api.objectGetClass(serviceCreature) == viewBindings.classeExt)
                ? serviceCreature : nullptr;
        }
        if (!champBus && cacheChampBus && service && viewBindings.classeBus && apiEtatOptionsPrete) {
            for (void* c = api.objectGetClass(service); c && !champBus; c = api.classGetParent(c)) {
                void* iter = nullptr;
                while (void* f = apiEtatOptions.champSuivant(c, &iter)) {
                    if ((apiEtatOptions.drapeauxChamp(f) & 0x10) != 0) continue;
                    const void* t = apiEtatOptions.typeChamp(f);
                    if (t && vueApi.classFromType(t) == viewBindings.classeBus) {
                        champBus = f;
                        *cacheChampBus = f;
                        break;
                    }
                }
            }
        }
        if (champBus && service) {
            const int s = SessionProprietaireSecondaire(service, champBus);
            session = EstSessionSecondaire(s) ? s : 0;
            if (appel == AppelSession::AutomateSpellListUpdate && EstSessionSecondaire(s)) {
                static bool spellListBObserve = false;
                if (!spellListBObserve) {
                    spellListBObserve = true;
                    LogVerbose("spells=update_next_frame_isolated");
                }
            }
            if (appel == AppelSession::AutomateZoneDeplacementCombat && EstSessionSecondaire(s)) {
                static bool zoneDeplacementBObserve = false;
                if (!zoneDeplacementBObserve) {
                    zoneDeplacementBObserve = true;
                    LogVerbose("combat=movement_area_refresh_isolated");
                }
            }
        }
    }
    const auto avant = EntreContexteVisuel(session);
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelAutomateEtapePortageCombat(void* automate, const void* original, const void* methode) {
    // Carry/Throw combat steps await UniTask.WaitUntil then resume outside session context.
    // Both state machines store their display class at +0x18 with carrier/carried AnimatedEntity at +0x10/+0x18.
    int session = SESSION_INDETERMINEE;
    if (GetCurrentThreadId() == mainThread && MondeSecondaireActif()
        && apiMondePrete && apiFabriqueEntitesPrete && automate) {
        void* contexte = nullptr;
        std::memcpy(&contexte, static_cast<const char*>(automate) + 0x18, sizeof(contexte));
        if (contexte) {
            for (const size_t offsetEntite : {static_cast<size_t>(0x10), static_cast<size_t>(0x18)}) {
                void* entite = nullptr;
                std::memcpy(&entite, static_cast<const char*>(contexte) + offsetEntite, sizeof(entite));
                void* objet = ObjetDeLEntite(entite);
                if (vueApi.isAlive(objet, nullptr)) {
                    const int s = SessionDeScene(apiMonde.sceneObjet(objet, nullptr));
                    if (EstSessionValide(s)) {
                        session = s;
                        break;
                    }
                }
            }
        }
    }
    const auto avant = EntreContexteVisuel(session, OrigineBascule::Combat);
    __try {
        if (EstSessionSecondaire(session)) {
            static bool portageCombatBObserve = false;
            if (!portageCombatBObserve) {
                portageCombatBObserve = true;
                LogVerbose("combat=carry_step_isolated");
            }
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelPrepareInfobulleManipulateur(void* manipulateur, const void* original, const void* methode) {
    // The UI Toolkit timer runs outside the view context. Restore it before reading
    // UIActionBar.s_items or attaching the tooltip.
    int session = SESSION_INDETERMINEE;
    if (GetCurrentThreadId() == mainThread && MondeSecondaireActif() && apiInterfacePrete && manipulateur) {
        void* cible = nullptr;
        if (viewBindings.initialized && viewBindings.manipulateurTarget) {
            cible = viewBindings.manipulateurTarget(manipulateur, nullptr);
        } else {
            std::memcpy(&cible, static_cast<const char*>(manipulateur) + 0x10, sizeof(cible));
        }
        if (cible) {
            void* panneau = apiInterface.panneauVisuel(cible, nullptr);
            if (panneau) {
                const int s = SessionDuPanneau(panneau);
                if (EstSessionValide(s)) session = s;
            }
        }
    }
    const auto avant = EntreContexteVisuel(session);
    __try {
        if (EstSessionSecondaire(session) && !tooltipManipulateurBObserve) {
            tooltipManipulateurBObserve = true;
            LogVerbose("ui=manipulator_tooltip_isolated");
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(manipulateur, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelInfobulleBanniereTimer(void* builder, const void* original, const void* methode) {
    // Delayed banner tooltips need the originating view's UI root when the timer fires.
    int session = SESSION_INDETERMINEE;
    if (GetCurrentThreadId() == mainThread && MondeSecondaireActif() && builder) {
        void* champCache = nullptr;
        void* champTooltip = nullptr;
        for (void* cls = api.objectGetClass(builder); cls; cls = api.classGetParent(cls)) {
            if (!champCache) champCache = api.classGetFieldFromName(cls, "m_cachedDataService");
            if (!champTooltip) champTooltip = api.classGetFieldFromName(cls, "m_tooltip");
            if (champCache && champTooltip) break;
        }
        if (champCache && apiEtatOptionsPrete && apiInterfacePrete) {
            void* cache = nullptr;
            api.fieldGetValue(builder, champCache, &cache);
            if (cache && api.objectGetClass(cache) == apiEtatOptions.cache) {
                void* bus = nullptr;
                api.fieldGetValue(cache, apiEtatOptions.bus, &bus);
                const int s = SessionDuBusVisuel(bus);
                if (EstSessionValide(s)) session = s;
            }
        }
        if (!EstSessionValide(session) && champTooltip && apiInterfacePrete) {
            void* tooltip = nullptr;
            api.fieldGetValue(builder, champTooltip, &tooltip);
            if (tooltip && EstElementVisuel(tooltip)) {
                void* panneau = apiInterface.panneauVisuel(tooltip, nullptr);
                if (panneau) {
                    const int s = SessionDuPanneau(panneau);
                    if (EstSessionValide(s)) session = s;
                }
            }
        }
    }
    const auto avant = EntreContexteVisuel(session);
    __try {
        if (EstSessionSecondaire(session) && !tooltipBanniereBObserve) {
            tooltipBanniereBObserve = true;
            LogVerbose("ui=banner_tooltip_isolated");
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(builder, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelGardeCurseurDofus(std::uintptr_t arg0, std::uintptr_t arg1, AppelSession appel,
                            const void* original, const void* methode) {
    // DofusCursor controls the process-wide cursor. Background map and UI updates
    // must leave the foreground cursor intact.
    if (MondeSecondaireActif() && GetCurrentThreadId() == mainThread && EstSessionValide(sessionVisuelle)) {
        const int focus = SessionFenetrePremierPlan();
        if (EstSessionValide(focus) && sessionVisuelle != focus) {
            static bool journalise = false;
            if (!journalise) {
                journalise = true;
                LogVerbose("cursor=background_flicker_blocked");
            }
            return;
        }
    }
    switch (appel) {
    case AppelSession::GardeCurseurDofus0:
        reinterpret_cast<void (*)(const void*)>(original)(methode);
        break;
    case AppelSession::GardeCurseurDofus1:
        reinterpret_cast<void (*)(std::uintptr_t, const void*)>(original)(arg0, methode);
        break;
    case AppelSession::GardeCurseurDofus2:
        reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t, const void*)>(original)(arg0, arg1, methode);
        break;
    default:
        break;
    }
}


void AppelFpsChargementCarteErf(int cadence, const void* original, const void* methode) {
    // A map loader can restore a stale frame rate from +0x108. MaintientCadencePremierPlan
    // owns the shared frame rate across concurrent loads.
    if (MondeSecondaireActif() && GetCurrentThreadId() == mainThread) {
        static bool journalise = false;
        if (!journalise) {
            journalise = true;
            LogVerbose("world=map_load_fps_override_ignored");
        }
        return;
    }
    reinterpret_cast<void (*)(int, const void*)>(original)(cadence, methode);
}


static thread_local int profondeurAttenteJetonRelogin = 0;

void AppelAutomateAttenteJetonRelogin(void* automate, const void* original, const void* methode) {
    // WaitForReloginToken resumes outside the view context. Apply the owning session's
    // timeout guard before advancing the continuation.
    if (GetCurrentThreadId() != mainThread || !automate) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        return;
    }

    int session = SESSION_INDETERMINEE;
    if (viewBindings.initialized && viewBindings.champBusAuthPz && apiInterfacePrete) {
        void* authService = nullptr;
        std::memcpy(&authService, static_cast<const char*>(automate) + 0x18, sizeof(authService));
        if (authService) {
            void* bus = nullptr;
            api.fieldGetValue(authService, viewBindings.champBusAuthPz, &bus);
            if (bus) {
                session = SessionDuBusVisuel(bus);
            }
        }
    }
    if (!EstSessionValide(session)) {
        if (EstSessionValide(sessionVisuelle)) {
            session = sessionVisuelle;
        } else if (!MondeSecondaireActif()) {
            session = 0;
        }
    }

    static std::array<ReloginTokenWaitGuard, MAX_SESSIONS> reloginWaitGuards{};
    if (EstSessionValide(session)) {
        std::int32_t state = 0;
        float elapsed = 0.0f;
        std::memcpy(&state, automate, sizeof(state));
        std::memcpy(&elapsed, static_cast<const char*>(automate) + 0x20, sizeof(elapsed));
        const float adjusted = reloginWaitGuards[session].PrepareMoveNext(
            automate, state, elapsed, GetTickCount64());
        if (state == 0 && adjusted != elapsed) {
            std::memcpy(static_cast<char*>(automate) + 0x20, &adjusted, sizeof(adjusted));
        }
    }

    ++profondeurAttenteJetonRelogin;
    if (MondeSecondaireActif() && EstSessionValide(session)) {
        const auto avant = EntreContexteVisuel(session);
        __try {
            if (EstSessionSecondaire(session)) {
                static bool journalise = false;
                if (!journalise) {
                    journalise = true;
                    LogVerbose("auth=relogin_token_wait_isolated");
                }
            }
            reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        } __finally {
            --profondeurAttenteJetonRelogin;
            QuitteContexteVisuel(avant);
        }
    } else {
        __try {
            reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        } __finally {
            --profondeurAttenteJetonRelogin;
        }
    }

    if (EstSessionValide(session)) {
        std::int32_t stateAfter = 0;
        std::memcpy(&stateAfter, automate, sizeof(stateAfter));
        reloginWaitGuards[session].FinishMoveNext(automate, stateAfter);
    }
}


void AppelConstructeurEcranAuthBdc(void* evenement, bool autoConnect, bool showLoginUi,
                                   const void* original, const void* methode) {
    // Only the relogin fallback needs a visible form. Startup auto-connect uses the same flags.
    const bool depuisAttenteRelogin = GetCurrentThreadId() == mainThread && profondeurAttenteJetonRelogin > 0;
    const auto flags = NormalizeAuthScreenFlags(autoConnect, showLoginUi, depuisAttenteRelogin);
    if (flags.promoted) {
        static std::uint32_t promotions = 0;
        if (promotions < 16) {
            ++promotions;
            Log("auth=empty_screen_promoted_to_login");
        }
    }
    reinterpret_cast<void (*)(void*, bool, bool, const void*)>(original)(
        evenement, flags.autoConnect, flags.showLoginUi, methode);
}


void AppelAjouteElementCarteUi(void* parent, void* enfant, const void* original, const void* methode) {
    if (parent && enfant && apiMondePrete && apiMonde.parentVisuel) {
        void* parentActuel = apiMonde.parentVisuel(enfant, nullptr);
        if (parentActuel == parent) {
            void* panneauEnfant = (apiInterfacePrete && apiInterface.panneauVisuel)
                ? apiInterface.panneauVisuel(enfant, nullptr) : nullptr;
            void* panneauParent = (apiInterfacePrete && apiInterface.panneauVisuel)
                ? apiInterface.panneauVisuel(parent, nullptr) : nullptr;
            if (ShouldSkipRedundantVisualAdd(parentActuel, parent, panneauEnfant, panneauParent)) {
                static bool journalise = false;
                if (!journalise) {
                    journalise = true;
                    LogVerbose("map_ui=redundant_add_skipped");
                }
                return;
            }
        }
    }
    reinterpret_cast<void (*)(void*, void*, const void*)>(original)(parent, enfant, methode);
}


static MapRefreshCoalescer<32> fileRafraichissementsCarteUi{};
static thread_local bool enDrainageRafraichissementCarteUi = false;

static int SessionDeCarteUi(void* carteUi) noexcept {
    if (!carteUi || !apiCartePrete || !apiInterfacePrete || !apiInterface.panneauVisuel) {
        return EstSessionValide(sessionVisuelle) ? sessionVisuelle : 0;
    }
    void* element = nullptr;
    if (apiCarte.champElementDragCarteUiFhw) {
        api.fieldGetValue(carteUi, apiCarte.champElementDragCarteUiFhw, &element);
    }
    if (!element && apiCarte.champElementCarteUiFhw) {
        api.fieldGetValue(carteUi, apiCarte.champElementCarteUiFhw, &element);
    }
    void* panneau = element ? apiInterface.panneauVisuel(element, nullptr) : nullptr;
    if (panneau) {
        const int s = SessionDuPanneau(panneau);
        if (EstSessionValide(s)) return s;
    }
    return EstSessionValide(sessionVisuelle) ? sessionVisuelle : 0;
}

static void ExecuteUnRafraichissementCarteUi(const PendingMapRefresh& entree) {
    if (!entree.weakHandle) return;
    void* carteUi = vueApi.target(entree.weakHandle);
    vueApi.release(entree.weakHandle);
    if (!carteUi || !entree.original) return;
    const int s = EstSessionValide(entree.session) ? entree.session : SessionDeCarteUi(carteUi);
    if (EstSessionSecondaire(s) && !vues[s].window) return;
    const auto fn = reinterpret_cast<void (*)(void*, bool, const void*)>(entree.original);
    if (MondeSecondaireActif() && EstSessionValide(s)) {
        const auto avant = EntreContexteVisuel(s);
        __try {
            fn(carteUi, false, entree.method);
        } __finally {
            QuitteContexteVisuel(avant);
        }
    } else {
        fn(carteUi, false, entree.method);
    }
}

void AppelRafraichitMarqueursCarteUi(void* carteUi, bool reconstruitTuiles, const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !vueApiReady || !carteUi || reconstruitTuiles
        || enDrainageRafraichissementCarteUi) {
        reinterpret_cast<void (*)(void*, bool, const void*)>(original)(carteUi, reconstruitTuiles, methode);
        return;
    }
    const int s = SessionDeCarteUi(carteUi);
    const auto status = fileRafraichissementsCarteUi.Enqueue(
        carteUi, original, methode, s,
        [](void* h) { return h ? vueApi.target(h) : nullptr; },
        [](void* obj) { return vueApi.keepWeak(obj, false); });
    if (status == MapRefreshEnqueueStatus::Full) {
        reinterpret_cast<void (*)(void*, bool, const void*)>(original)(carteUi, reconstruitTuiles, methode);
        return;
    }
    if (status == MapRefreshEnqueueStatus::Coalesced) {
        static bool journalise = false;
        if (!journalise) {
            journalise = true;
            LogVerbose("map_ui=marker_refreshes_coalesced");
        }
    }
}

void DraineRafraichissementsCarteUi() {
    if (GetCurrentThreadId() != mainThread || !vueApiReady || enDrainageRafraichissementCarteUi
        || fileRafraichissementsCarteUi.PendingCount() == 0) {
        return;
    }
    enDrainageRafraichissementCarteUi = true;
    __try {
        fileRafraichissementsCarteUi.Drain([](const PendingMapRefresh& entree) {
            ExecuteUnRafraichissementCarteUi(entree);
        });
    } __finally {
        enDrainageRafraichissementCarteUi = false;
    }
}


static MinimapDisplayStaggerQueue<16> fileAffichageMinimapCarteUi{};
static thread_local bool enDrainageAffichageMinimapCarteUi = false;
static constexpr std::uint64_t kEcartTramesAffichageMinimap = 2;

static void ExecuteUnAffichageMinimapCarteUi(const PendingMinimapDisplay& entree) {
    if (!entree.weakHandle) return;
    void* carteUi = vueApi.target(entree.weakHandle);
    vueApi.release(entree.weakHandle);
    if (!carteUi || !entree.original) return;
    const int s = EstSessionValide(entree.session) ? entree.session : SessionDeCarteUi(carteUi);
    if (EstSessionSecondaire(s) && !vues[s].window) return;
    const auto invoque = [&]() {
        if (entree.isBannerDisplay) {
            reinterpret_cast<void (*)(void*, void*, const void*)>(entree.original)(carteUi, nullptr, entree.method);
        } else {
            reinterpret_cast<void (*)(void*, bool, const void*)>(entree.original)(carteUi, entree.flag, entree.method);
        }
    };
    if (MondeSecondaireActif() && EstSessionValide(s)) {
        const auto avant = EntreContexteVisuel(s);
        __try {
            invoque();
        } __finally {
            QuitteContexteVisuel(avant);
        }
    } else {
        invoque();
    }
}

void AppelAfficheMinimapCarteUi(void* carteUi, bool flag, const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !vueApiReady || !carteUi || !MondeSecondaireActif()
        || enDrainageAffichageMinimapCarteUi) {
        reinterpret_cast<void (*)(void*, bool, const void*)>(original)(carteUi, flag, methode);
        return;
    }
    const int s = SessionDeCarteUi(carteUi);
    const int focus = SessionFenetrePremierPlan();
    const bool estPremierPlan = !EstSessionValide(s) || (focus >= 0 && s == focus);
    if (!fileAffichageMinimapCarteUi.ShouldDefer(estPremierPlan, compteurTramesRendu, kEcartTramesAffichageMinimap)) {
        fileAffichageMinimapCarteUi.RecordImmediateDispatch(compteurTramesRendu);
        reinterpret_cast<void (*)(void*, bool, const void*)>(original)(carteUi, flag, methode);
        return;
    }
    const auto status = fileAffichageMinimapCarteUi.Enqueue(
        carteUi, flag, original, methode, s,
        [](void* h) { return h ? vueApi.target(h) : nullptr; },
        [](void* obj) { return vueApi.keepWeak(obj, false); },
        false);
    if (status == MapRefreshEnqueueStatus::Full) {
        fileAffichageMinimapCarteUi.RecordImmediateDispatch(compteurTramesRendu);
        reinterpret_cast<void (*)(void*, bool, const void*)>(original)(carteUi, flag, methode);
        return;
    }
    static bool journalise = false;
    if (!journalise) {
        journalise = true;
        LogVerbose("map_ui=minimap_displays_staggered");
    }
}

void AppelAfficheBanniereMinimap(void* carteUi, void* callback, const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !vueApiReady || !carteUi || callback || !MondeSecondaireActif()
        || enDrainageAffichageMinimapCarteUi) {
        reinterpret_cast<void (*)(void*, void*, const void*)>(original)(carteUi, callback, methode);
        return;
    }
    void* classe = api.objectGetClass(carteUi);
    const char* nomClasse = classe ? api.classGetName(classe) : nullptr;
    if (!nomClasse || std::strcmp(nomClasse, "CartographyBannerView") != 0) {
        reinterpret_cast<void (*)(void*, void*, const void*)>(original)(carteUi, callback, methode);
        return;
    }
    const int s = SessionDeCarteUi(carteUi);
    const int focus = SessionFenetrePremierPlan();
    const bool estPremierPlan = !EstSessionValide(s) || (focus >= 0 && s == focus);
    if (!fileAffichageMinimapCarteUi.ShouldDefer(estPremierPlan, compteurTramesRendu, kEcartTramesAffichageMinimap)) {
        fileAffichageMinimapCarteUi.RecordImmediateDispatch(compteurTramesRendu);
        reinterpret_cast<void (*)(void*, void*, const void*)>(original)(carteUi, callback, methode);
        return;
    }
    const auto status = fileAffichageMinimapCarteUi.Enqueue(
        carteUi, false, original, methode, s,
        [](void* h) { return h ? vueApi.target(h) : nullptr; },
        [](void* obj) { return vueApi.keepWeak(obj, false); },
        true);
    if (status == MapRefreshEnqueueStatus::Full) {
        fileAffichageMinimapCarteUi.RecordImmediateDispatch(compteurTramesRendu);
        reinterpret_cast<void (*)(void*, void*, const void*)>(original)(carteUi, callback, methode);
        return;
    }
    static bool journalise = false;
    if (!journalise) {
        journalise = true;
        LogVerbose("map_ui=minimap_displays_staggered");
    }
}

void DraineAffichagesMinimapCarteUi() {
    if (GetCurrentThreadId() != mainThread || !vueApiReady || enDrainageAffichageMinimapCarteUi
        || fileAffichageMinimapCarteUi.PendingCount() == 0) {
        return;
    }
    enDrainageAffichageMinimapCarteUi = true;
    __try {
        const int focus = SessionFenetrePremierPlan();
        fileAffichageMinimapCarteUi.DrainFocusedOrNextIfReady(
            focus, compteurTramesRendu, kEcartTramesAffichageMinimap,
            [](const PendingMinimapDisplay& entree) {
                ExecuteUnAffichageMinimapCarteUi(entree);
            });
    } __finally {
        enDrainageAffichageMinimapCarteUi = false;
    }
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
