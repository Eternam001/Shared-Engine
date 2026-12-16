#include "options_state.h"
#include "session_state.h"
#include "ui_state.h"
#include "audio/audio_fmod.h"
#include "presentation/view_composition.h"
#include "presentation/view_state.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include <client_symbols_generated.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <sddl.h>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

bool ServicesDistincts(void* premier, void* second, void* klass) {
    void* registrePremier = ReferenceField(premier, klass, symbols::Compositor_RegistryField);
    void* busPremier = ReferenceField(premier, klass, symbols::Compositor_BusField);
    void* registre = ReferenceField(second, klass, symbols::Compositor_RegistryField);
    void* bus = ReferenceField(second, klass, symbols::Compositor_BusField);
    return registrePremier && busPremier && registre && bus
        && registre != registrePremier && bus != busPremier;
}

bool EnregistreSessionSecondaire(int s, void* compositeur, void* documentA, void* documentB, void* lien) {
    auto* opt = OptionsDeSession(s);
    if (!opt || !ready || GetCurrentThreadId() != mainThread || !apiSessionPrete || !apiInterfacePrete
        || sessionsPubliees[s].load(std::memory_order_acquire)
        || !primaryHandle || documentA == documentB || !lien || !compositeur) {
        return false;
    }
    void* premier = vueApi.target(primaryHandle);
    if (!premier || premier == compositeur || !InstanceVivante(compositeur, apiSession.classeCompositeur)
        || !ServicesDistincts(premier, compositeur, apiSession.classeCompositeur)
        || !InstanceVivante(documentA, apiSession.classeDocument) || !InstanceVivante(documentB, apiSession.classeDocument)
        || api.objectGetClass(lien) != apiSession.classeLien || !apiSession.lienOuvert(lien, nullptr)) {
        return false;
    }
    void* lienA = nullptr;
    pointeurApi.litStatique(apiSession.lienPrimaireStatique, &lienA);
    if (!lienA || lienA == lien || !apiSession.lienOuvert(lienA, nullptr)) {
        return false;
    }
    void* travailleurA = ReferenceField(lienA, apiSession.classeLien, "m_worker");
    void* travailleurB = ReferenceField(lien, apiSession.classeLien, "m_worker");
    void* racine = apiSession.objetDocument(documentB, nullptr);
    void* reglages = apiSession.reglagesDocument(documentB, nullptr);
    void* reglagesPrincipaux = apiSession.reglagesDocument(documentA, nullptr);
    if (!travailleurA || !travailleurB || travailleurA == travailleurB
        || !racine || racine == apiSession.objetDocument(documentA, nullptr)
        || !InstanceVivante(reglagesPrincipaux, vueApi.panelClass)) {
        return false;
    }
    void* bus = nullptr;
    api.fieldGetValue(compositeur, apiSession.champBusCompositeur, &bus);
    if (!bus || bus == ReferenceField(premier, apiSession.classeCompositeur, symbols::Compositor_BusField)) {
        return false;
    }
    for (int k = 1; k < MAX_SESSIONS; ++k) {
        const auto* autre = sessionsPubliees[k].load(std::memory_order_acquire);
        if (autre && (autre->bus == bus || autre->compositeur == compositeur || autre->lien == lien)) {
            return false;
        }
    }
    SessionSecondaire nouvelle{compositeur, bus, lien, racine, documentA, documentB, {}};
    const std::array<void*, 6> objets{nouvelle.compositeur, nouvelle.bus, nouvelle.lien, nouvelle.racine, documentA, documentB};
    for (size_t i = 0; i < objets.size(); ++i) {
        nouvelle.references[i] = vueApi.keep(objets[i], true);
        if (!nouvelle.references[i]) {
            for (size_t j = 0; j < i; ++j) {
                vueApi.release(nouvelle.references[j]);
            }
            return false;
        }
    }
    if (!reglages || reglages == reglagesPrincipaux) {
        void* copie = apiSession.dupliqueObjet(reglagesPrincipaux, nullptr);
        if (!InstanceVivante(copie, vueApi.panelClass) || copie == reglagesPrincipaux) {
            for (void* handle : nouvelle.references) {
                vueApi.release(handle);
            }
            return false;
        }
        apiSession.affecteReglages(documentB, copie, nullptr);
    }
    if (!PrepareCalquesSecondaires(s)) {
        for (void* handle : nouvelle.references) vueApi.release(handle);
        return false;
    }
    sessionsSecondaires[s] = nouvelle;
    // Clear any loaded-option flags left by a previous session in this slot before
    // publishing the new bus, so CachedDataService.SubscribeToChangesAfterLoad defers
    // callbacks until this session loads its own options.
    ReinitialiseOptionsSession(s);
    InterlockedExchangePointer(&opt->bus, bus);
    sessionsPubliees[s].store(&sessionsSecondaires[s], std::memory_order_release);
    char msg[80]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "session=links_isolated session=%c", LettreSession(s));
    LogVerbose(msg);
    return true;
}


bool VueDeSessionSecondaire(int s, void* compositeur, void* panneauA, void* panneauB) {
    if (!EstSessionSecondaire(s)) return false;
    const auto* session = sessionsPubliees[s].load(std::memory_order_acquire);
    return session && session->compositeur == compositeur && panneauA && panneauB
        && panneauA == apiSession.reglagesDocument(session->documentA, nullptr)
        && panneauB == apiSession.reglagesDocument(session->documentB, nullptr);
}


bool OuvreRacineVuesSecondaires(int s) {
    auto* opt = OptionsDeSession(s);
    if (!opt) return false;
    void* objet = nullptr;
    if (!typeCanvasPartage) typeCanvasPartage = TypeUnity(apiAmorcage.classeCanvas);
    if (!typeDocumentPartage) typeDocumentPartage = TypeUnity(apiSession.classeDocument);
    char nomObj[32]{};
    _snprintf_s(nomObj, sizeof(nomObj), _TRUNCATE, "Vues Dofus %c", LettreSession(s));
    if (!typeCanvasPartage || !typeDocumentPartage
        || !ConstruitObjet(objet, apiAmorcage.classeObjet, apiAmorcage.constructeurObjet, nomObj)) return false;
    const auto scene = rendusSessions[s].scene;
    apiMonde.deplaceObjet(objet, scene, nullptr);
    void* transform = apiInstancesVues.transformObjet(objet, nullptr);
    if (!transform || apiMonde.sceneObjet(objet, nullptr) != scene) {
        vueApi.detruitObjet(objet, nullptr);
        return false;
    }
    referenceParentVues[s] = vueApi.keep(transform, true);
    if (!referenceParentVues[s]) return false;
    InterlockedExchangePointer(&opt->parentVues, transform);
    return true;
}


int CompteDuRegistreServices(void* registre) {
    if (!registre || !apiFabriqueEntitesPrete) return -1;
    void* champ = apiFabriqueEntites.champRegistreCompositeur;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (amorcages[s].compositeur && amorcages[s].etat != EtatAmorcage::Termine) {
            void* regS = nullptr;
            api.fieldGetValue(amorcages[s].compositeur, champ, &regS);
            if (registre == regS) return s;
        }
        if (const auto* session = sessionsPubliees[s].load(std::memory_order_acquire); session && session->compositeur) {
            void* regS = nullptr;
            api.fieldGetValue(session->compositeur, champ, &regS);
            if (registre == regS) return s;
        }
    }
    if (primaryHandle) {
        void* compA = vueApi.target(primaryHandle);
        void* regA = nullptr;
        if (compA) api.fieldGetValue(compA, champ, &regA);
        if (registre == regA) return 0;
    }
    return -1;
}


std::uintptr_t AppelConvertisseursActeurs(void* argument, std::uintptr_t suivant, void* progression,
                                          AppelSession appel, const void* original, const void* methode) {
    int cible = -1;
    const bool surThreadUnity = GetCurrentThreadId() == mainThread && apiFabriqueEntitesPrete && argument;
    if (surThreadUnity) {
        void* registre = nullptr;
        if (appel == AppelSession::EnregistreRegistreConvertisseur) {
            registre = argument;
        } else if (api.objectGetClass(argument) == apiFabriqueEntites.classeEvs) {
            api.fieldGetValue(argument, apiFabriqueEntites.champRegistreEvs, &registre);
        }
        cible = CompteDuRegistreServices(registre);
        if (EstSessionSecondaire(cible) && !convertisseursActeurs[cible]
            && amorcages[cible].etat != EtatAmorcage::Termine) {
            PrepareConvertisseursActeurs(cible);
        }
    }
    const bool bascule = surThreadUnity && EstSessionValide(cible)
        && convertisseursActeurs[0] != nullptr && convertisseursActeurs[cible] != nullptr;
    const int avant = convertisseursActeursActif;
    if (bascule) ChangeConvertisseursActeurs(cible);
    std::uintptr_t resultat = 0;
    __try {
        if (appel == AppelSession::InitialiseConvertisseursActeurs
            || appel == AppelSession::EnregistreRegistreConvertisseur) {
            reinterpret_cast<void (*)(void*, const void*)>(original)(argument, methode);
            if (appel == AppelSession::InitialiseConvertisseursActeurs && EstSessionSecondaire(cible)
                && !convertisseursBObserves) {
                convertisseursBObserves = true;
                LogVerbose("entities=actor_converters_isolated");
            }
        } else if (appel == AppelSession::CreeInfoActeurType) {
            resultat = reinterpret_cast<std::uintptr_t (*)(void*, std::int64_t, int, const void*)>(original)(
                argument, static_cast<std::int64_t>(suivant),
                static_cast<int>(reinterpret_cast<std::uintptr_t>(progression)), methode);
        } else {
            resultat = reinterpret_cast<std::uintptr_t (*)(void*, void*, const void*)>(original)(
                argument, reinterpret_cast<void*>(suivant), methode);
        }
    } __finally {
        if (bascule) ChangeConvertisseursActeurs(avant);
    }
    return resultat;
}


bool DemarreLiaisonSecondaire(int s, void* parametres) {
    if (!EstSessionSecondaire(s)) return false;
    auto& amorce = amorcages[s];
    if (!parametres || !ready.load(std::memory_order_acquire) || GetCurrentThreadId() != mainThread
        || !primaryHandle || !vueApi.target(primaryHandle) || !apiAmorcagePrete || !vueApiReady || !apiMondePrete
        || !apiInterfacePrete || amorce.etat != EtatAmorcage::Disponible
        || sessionsPubliees[s].load(std::memory_order_acquire)
        || api.objectGetClass(parametres) != apiAmorcage.classeParametres || !ParametresDistincts(parametres)) {
        return false;
    }
    if (!PrepareReseauSecondaire()) return false;
    void* lien = pointeurApi.alloueObjet(apiSession.classeLien);
    if (!lien) {
        return false;
    }
    amorce.referenceLien = vueApi.keep(lien, false);
    if (!amorce.referenceLien) {
        return false;
    }
    amorce.etat = EtatAmorcage::AArreter;
    void* arguments[]{parametres};
    void* exception = nullptr;
    pointeurApi.appelle(apiAmorcage.constructeurLien, lien, arguments, &exception);
    if (exception) {
        return false;
    }
    amorce.lien = lien;
    apiSession.ouvreLien(&amorce.tache, lien, nullptr);
    if (amorce.tache.source) {
        amorce.referenceTache = vueApi.keep(amorce.tache.source, false);
        if (!amorce.referenceTache) {
            return false;
        }
    }
    amorce.etat = EtatAmorcage::Liaison;
    amorce.echeance = GetTickCount64() + DELAI_LIAISON_MS;
    char msg[80]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "session=connecting session=%c", LettreSession(s));
    Log(msg);
    return true;
}


namespace {

PSECURITY_DESCRIPTOR CreeDescripteurPipeUtilisateurCourant() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return nullptr;
    DWORD taille = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &taille);
    std::vector<std::uint8_t> buf(taille);
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (taille > 0 && GetTokenInformation(token, TokenUser, buf.data(), taille, &taille)) {
        const auto* user = reinterpret_cast<const TOKEN_USER*>(buf.data());
        LPWSTR sidStr = nullptr;
        if (user && user->User.Sid && ConvertSidToStringSidW(user->User.Sid, &sidStr) && sidStr) {
            // Restrict access to the current user. Medium integrity lets a non-elevated launcher
            // connect to an elevated host.
            wchar_t sddl[256]{};
            _snwprintf_s(sddl, std::size(sddl), _TRUNCATE, L"D:(A;;GRGW;;;%s)S:(ML;;NW;;;ME)", sidStr);
            ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr);
            LocalFree(sidStr);
        }
    }
    CloseHandle(token);
    return sd;
}

bool LitUtilisateurToken(HANDLE processus, TOKEN_USER* user, DWORD capacite) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(processus, TOKEN_QUERY, &token)) return false;
    DWORD taille = 0;
    const bool ok = GetTokenInformation(token, TokenUser, user, capacite, &taille) != FALSE;
    CloseHandle(token);
    return ok;
}

bool MemeUtilisateurProcessus(HANDLE processus) {
    constexpr DWORD capacite = sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE;
    alignas(TOKEN_USER) BYTE moi[capacite]{};
    alignas(TOKEN_USER) BYTE pair[capacite]{};
    auto* monUser = reinterpret_cast<TOKEN_USER*>(moi);
    auto* pairUser = reinterpret_cast<TOKEN_USER*>(pair);
    return LitUtilisateurToken(GetCurrentProcess(), monUser, capacite)
        && LitUtilisateurToken(processus, pairUser, capacite)
        && EqualSid(monUser->User.Sid, pairUser->User.Sid) != FALSE;
}

bool IntegriteClientMinimale(HANDLE processus) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(processus, TOKEN_QUERY, &token)) return false;
    constexpr DWORD capacite = sizeof(TOKEN_MANDATORY_LABEL) + SECURITY_MAX_SID_SIZE;
    alignas(TOKEN_MANDATORY_LABEL) BYTE buf[capacite]{};
    DWORD taille = 0;
    bool ok = false;
    if (GetTokenInformation(token, TokenIntegrityLevel, buf, capacite, &taille)) {
        const auto* label = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(buf);
        if (label->Label.Sid) {
            const PUCHAR count = GetSidSubAuthorityCount(label->Label.Sid);
            if (count && *count > 0) {
                const DWORD rid = *GetSidSubAuthority(label->Label.Sid, static_cast<DWORD>(*count - 1));
                ok = rid >= SECURITY_MANDATORY_MEDIUM_RID;
            }
        }
    }
    CloseHandle(token);
    return ok;
}

bool IdentifieFichierSansReparse(const wchar_t* chemin, FILE_ID_INFO& identite) {
    HANDLE fichier = CreateFileW(chemin, FILE_READ_ATTRIBUTES,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (fichier == INVALID_HANDLE_VALUE) return false;
    FILE_ATTRIBUTE_TAG_INFO attr{};
    const bool ok = GetFileInformationByHandleEx(fichier, FileAttributeTagInfo, &attr, sizeof(attr)) != FALSE
        && (attr.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0
        && (attr.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0
        && GetFileInformationByHandleEx(fichier, FileIdInfo, &identite, sizeof(identite)) != FALSE;
    CloseHandle(fichier);
    return ok;
}

bool EstMemeImageLocale(const wchar_t* imageClient, DWORD longueurClient, const wchar_t* cheminAttendu) {
    if (!imageClient || !longueurClient || !cheminAttendu || !*cheminAttendu) return false;
    wchar_t canonique[MAX_PATH]{};
    const DWORD longueurAttendue = GetFullPathNameW(cheminAttendu, MAX_PATH, canonique, nullptr);
    if (longueurAttendue == 0 || longueurAttendue >= MAX_PATH) return false;
    if (CompareStringOrdinal(imageClient, static_cast<int>(longueurClient),
                             canonique, static_cast<int>(longueurAttendue), TRUE) != CSTR_EQUAL) {
        return false;
    }
    FILE_ID_INFO idClient{}, idAttendu{};
    return IdentifieFichierSansReparse(imageClient, idClient)
        && IdentifieFichierSansReparse(canonique, idAttendu)
        && idClient.VolumeSerialNumber == idAttendu.VolumeSerialNumber
        && std::memcmp(&idClient.FileId, &idAttendu.FileId, sizeof(idClient.FileId)) == 0;
}

bool EstClientHotAttachAutorise(HANDLE pipe) {
    ULONG clientPid = 0;
    if (!GetNamedPipeClientProcessId(pipe, &clientPid) || clientPid == 0) return false;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, clientPid);
    if (!proc) return false;
    wchar_t image[MAX_PATH]{};
    DWORD taille = MAX_PATH;
    const bool ok = MemeUtilisateurProcessus(proc)
        && IntegriteClientMinimale(proc)
        && QueryFullProcessImageNameW(proc, 0, image, &taille) != FALSE
        && taille > 0 && taille < MAX_PATH;
    CloseHandle(proc);
    if (!ok) return false;

    wchar_t imageHote[MAX_PATH]{};
    const DWORD tailleHote = GetModuleFileNameW(nullptr, imageHote, MAX_PATH);
    if (tailleHote == 0 || tailleHote >= MAX_PATH) return false;

    if (EstMemeImageLocale(image, taille, imageHote)) return true;

    const wchar_t* sepHote = std::wcsrchr(imageHote, L'\\');
    if (!sepHote) return false;
    const std::size_t longueurDossier = static_cast<std::size_t>(sepHote - imageHote + 1);
    wchar_t dossierHote[MAX_PATH]{};
    if (longueurDossier >= MAX_PATH) return false;
    std::wmemcpy(dossierHote, imageHote, longueurDossier);
    dossierHote[longueurDossier] = L'\0';

    const auto verifieDansDossier = [&](const wchar_t* nomExe) {
        wchar_t candidat[MAX_PATH]{};
        if (_snwprintf_s(candidat, std::size(candidat), _TRUNCATE, L"%s%s", dossierHote, nomExe) < 0) return false;
        return EstMemeImageLocale(image, taille, candidat);
    };
    return verifieDansDossier(L"Dofus.exe")
        || verifieDansDossier(L"Dofus.original.exe")
        || IsAuthorizedHotAttachClientExe(image, dossierHote);
}

DWORD TransfertPipeHotAttach(HANDLE pipe, void* buf, DWORD taille, bool ecriture, DWORD timeoutMs) {
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) return 0;
    DWORD transferes = 0;
    BOOL ok = ecriture ? WriteFile(pipe, buf, taille, &transferes, &ov)
                       : ReadFile(pipe, buf, taille, &transferes, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, timeoutMs) != WAIT_OBJECT_0) {
            CancelIoEx(pipe, &ov);
        }
        ok = GetOverlappedResult(pipe, &ov, &transferes, TRUE);
    }
    CloseHandle(ov.hEvent);
    return ok ? transferes : 0;
}

bool EstEntierPositifStrict(const char* s, long minVal, long maxVal) {
    if (!s || !*s) return false;
    for (const char* p = s; *p; ++p) {
        if (*p < '0' || *p > '9') return false;
    }
    char* fin = nullptr;
    const long v = std::strtol(s, &fin, 10);
    return fin && *fin == '\0' && v >= minVal && v <= maxVal;
}

bool EstJetonAsciiStrict(const char* s, std::size_t maxLen, bool autoriseBase64) {
    if (!s || !*s) return false;
    std::size_t len = 0;
    for (const char* p = s; *p; ++p, ++len) {
        if (len >= maxLen) return false;
        const unsigned char c = static_cast<unsigned char>(*p);
        const bool alnum = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        const bool ponct = c == '.' || c == '_' || c == '-';
        const bool b64 = autoriseBase64 && (c == '+' || c == '/' || c == '=');
        if (!alnum && !ponct && !b64) return false;
    }
    return len > 0;
}

using LauncherFields = decltype(ParametresLanceurSession::valeurs);

bool DecodeLauncherFields(std::string_view request, LauncherFields& values) {
    if (request.find('\0') != std::string_view::npos) return false;
    for (auto& field : values) {
        const auto separator = request.find('\n');
        auto value = request.substr(0, separator);
        while (!value.empty() && value.back() == '\r') value.remove_suffix(1);
        if (value.empty() || value.size() >= field.size()) return false;
        std::memcpy(field.data(), value.data(), value.size());
        request.remove_prefix(separator == request.npos ? request.size() : separator + 1);
    }
    return EstEntierPositifStrict(values[0].data(), 1, 65535)
        && EstJetonAsciiStrict(values[1].data(), 64, false)
        && EstJetonAsciiStrict(values[2].data(), 64, false)
        && EstEntierPositifStrict(values[3].data(), 1, LONG_MAX)
        && EstJetonAsciiStrict(values[4].data(), values[4].size() - 1, true);
}

bool SlotDisponible(int s) {
    return !parametresLanceurSessions[s].pret && !parametresLanceurSessions[s].tente
        && amorcages[s].etat.load(std::memory_order_acquire) == EtatAmorcage::Disponible;
}

void PublieParametresLanceur(int s, const LauncherFields& values) {
    erreursSessionFermee[s].store(nullptr, std::memory_order_release);
    parametresLanceurSessions[s].valeurs = values;
    parametresLanceurSessions[s].pret = true;
    int cible = nombreSessionsCibles.load(std::memory_order_acquire);
    while (s + 1 > cible
        && !nombreSessionsCibles.compare_exchange_weak(cible, s + 1, std::memory_order_acq_rel)) {}
}

DWORD WINAPI ThreadServeurHotAttach(LPVOID) {
    const wchar_t* NOM_PIPE = GetHostConfig().hotAttachPipeName;
    PSECURITY_DESCRIPTOR sd = CreeDescripteurPipeUtilisateurCourant();
    if (!sd) {
        Log("hot_attach=sddl_failed");
        return 0;
    }
    SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), sd, FALSE};
    // Require the first local pipe instance and reject remote clients.
    HANDLE pipe = CreateNamedPipeW(
        NOM_PIPE,
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1,
        256,
        2048,
        3000,
        &sa);
    LocalFree(sd);
    if (pipe == INVALID_HANDLE_VALUE) {
        Log("hot_attach=exclusive_pipe_failed");
        return 0;
    }

    HANDLE evtConnect = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!evtConnect) {
        CloseHandle(pipe);
        return 0;
    }

    for (;;) {
        ResetEvent(evtConnect);
        OVERLAPPED ovConnect{};
        ovConnect.hEvent = evtConnect;
        bool connecte = ConnectNamedPipe(pipe, &ovConnect) != FALSE;
        if (!connecte) {
            const DWORD err = GetLastError();
            if (err == ERROR_PIPE_CONNECTED) {
                connecte = true;
            } else if (err == ERROR_IO_PENDING) {
                DWORD dummy = 0;
                connecte = WaitForSingleObject(evtConnect, INFINITE) == WAIT_OBJECT_0
                    && GetOverlappedResult(pipe, &ovConnect, &dummy, FALSE) != FALSE;
            }
        }
        if (connecte) {
            char tampon[1600]{};
            ScopedZeroMemory zeroTampon(tampon, sizeof(tampon));
            LauncherFields valeurs{};
            ScopedZeroMemory zeroValeurs(valeurs.data(), sizeof(valeurs));
            char reponse[64] = "ERR\n";

            if (EstClientHotAttachAutorise(pipe)) {
                DWORD total = 0;
                const ULONGLONG echeance = GetTickCount64() + 3000ULL;
                while (total + 1 < sizeof(tampon)) {
                    const ULONGLONG maintenant = GetTickCount64();
                    if (maintenant >= echeance) break;
                    const DWORD reste = static_cast<DWORD>(echeance - maintenant);
                    const DWORD lus = TransfertPipeHotAttach(pipe, tampon + total,
                        static_cast<DWORD>(sizeof(tampon) - 1 - total), false, reste);
                    if (lus == 0) break;
                    total += lus;
                    int lignes = 0;
                    for (DWORD i = 0; i < total; ++i) {
                        if (tampon[i] == '\n') ++lignes;
                    }
                    if (lignes >= 5) break;
                }
                if (DecodeLauncherFields({tampon, total}, valeurs)) {
                    int slotChoisi = -1;
                    AcquireSRWLockExclusive(&verrouHotAttach);
                    for (int s = 1; s < MAX_SESSIONS && hotAttachActif.load(std::memory_order_acquire); ++s) {
                        if (SlotDisponible(s)) {
                            PublieParametresLanceur(s, valeurs);
                            slotChoisi = s;
                            break;
                        }
                    }
                    ReleaseSRWLockExclusive(&verrouHotAttach);
                    if (slotChoisi >= 1) {
                        _snprintf_s(reponse, sizeof(reponse), _TRUNCATE, "OK:%lu:%c\n",
                                    GetCurrentProcessId(), LettreSession(slotChoisi));
                        char msg[96]{};
                        _snprintf_s(msg, sizeof(msg), _TRUNCATE, "hot_attach=received session=%c",
                                    LettreSession(slotChoisi));
                        Log(msg);
                    } else {
                        _snprintf_s(reponse, sizeof(reponse), _TRUNCATE, "FULL\n");
                    }
                }
            } else {
                Log("hot_attach=client_rejected");
            }
            TransfertPipeHotAttach(pipe, reponse, static_cast<DWORD>(std::strlen(reponse)), true, 2000);
        }
        DisconnectNamedPipe(pipe);
    }
}

} // namespace


bool StageFirstLauncherAccount(std::string_view request) {
    LauncherFields values{};
    ScopedZeroMemory zeroValues(values.data(), sizeof(values));
    if (!HoteUnityNeutre() || !DecodeLauncherFields(request, values)) return false;

    // Reserve the first visible slot before the named pipe can admit later launches.
    constexpr int firstView = PREMIERE_SESSION_SECONDAIRE;
    AcquireSRWLockExclusive(&verrouHotAttach);
    const bool staged = !hotAttachActif.load(std::memory_order_acquire) && SlotDisponible(firstView);
    if (staged) PublieParametresLanceur(firstView, values);
    ReleaseSRWLockExclusive(&verrouHotAttach);
    return staged;
}

void DemarreServeurHotAttach() {
    if (hotAttachActif.load(std::memory_order_acquire)) return;
    char valeur[16]{};
    const DWORD len = GetEnvironmentVariableA(GetHostConfig().hotAttachEnvVarA, valeur, static_cast<DWORD>(sizeof(valeur)));
    if (len == 0 || valeur[0] != '1') return;
    hotAttachActif.store(true, std::memory_order_release);
    HANDLE h = CreateThread(nullptr, 0, ThreadServeurHotAttach, nullptr, 0, nullptr);
    if (h) {
        CloseHandle(h);
        Log("hot_attach=listening");
    } else {
        hotAttachActif.store(false, std::memory_order_release);
        Log("hot_attach=thread_start_failed");
    }
    OnHotAttachServerStarted();
}

static std::atomic<int> derniereRevisionComptes{0};

bool HasPendingAccountRequest() {
    return ReadRequestedAccountRevision() > derniereRevisionComptes.load(std::memory_order_acquire);
}

static void ImportRequestedAccounts(ULONGLONG now) {
    const int revision = ReadRequestedAccountRevision();
    const int handled = derniereRevisionComptes.load(std::memory_order_acquire);
    if (revision <= handled) return;

    static ULONGLONG nextAttempt = 0;
    static ULONGLONG deadline = 0;
    if (now < nextAttempt) return;
    if (!deadline) deadline = now + DELAI_LIAISON_MS;
    nextAttempt = now + 250;

    std::array<AddedAccountLaunch, MAX_SECONDAIRES> accounts{};
    ScopedZeroMemory zeroAccounts(accounts.data(), sizeof(accounts));
    std::uint16_t slotMask = 0;
    const bool received = ReadPendingAccounts(slotMask, accounts.data());
    if (received || now >= deadline) {
        if (received) {
            constexpr std::uint16_t validMask = static_cast<std::uint16_t>(((1u << MAX_SESSIONS) - 1u) & ~1u);
            if ((slotMask & ~validMask) == 0) {
                std::size_t index = 0;
                AcquireSRWLockExclusive(&verrouHotAttach);
                for (int slot = PREMIERE_SESSION_SECONDAIRE; slot < MAX_SESSIONS; ++slot) {
                    if ((slotMask & (1u << slot)) == 0) continue;
                    const auto& account = accounts[index++];
                    const auto state = amorcages[slot].etat.load(std::memory_order_acquire);
                    const bool reusable = (state == EtatAmorcage::Disponible || state == EtatAmorcage::Termine)
                        && !parametresLanceurSessions[slot].pret;
                    if (!reusable) continue;

                    const bool valid = std::all_of(account.launchFields.begin(), account.launchFields.end(), [](const auto& field) {
                        return field[0] && std::memchr(field.data(), 0, field.size());
                    }) && LoadAddedAccountProfile(slot, account);
                    if (valid) {
                        erreursSessionFermee[slot].store(nullptr, std::memory_order_release);
                        if (amorcages[slot].referenceErreur) {
                            vueApi.release(amorcages[slot].referenceErreur);
                            amorcages[slot].referenceErreur = nullptr;
                        }
                        parametresLanceurSessions[slot].valeurs = account.launchFields;
                        parametresLanceurSessions[slot].tente = false;
                        parametresLanceurSessions[slot].pret = true;
                        amorcages[slot].etat.store(EtatAmorcage::Disponible, std::memory_order_release);
                        int cible = nombreSessionsCibles.load(std::memory_order_acquire);
                        while (slot + 1 > cible
                            && !nombreSessionsCibles.compare_exchange_weak(cible, slot + 1, std::memory_order_acq_rel)) {}
                    } else {
                        amorcages[slot].etat.store(EtatAmorcage::AArreter, std::memory_order_release);
                    }
                }
                ReleaseSRWLockExclusive(&verrouHotAttach);
            }
        }
        derniereRevisionComptes.store(revision, std::memory_order_release);
        deadline = 0;
        Log(received ? "host=account_batch_received" : "host=account_batch_unavailable");
    }
}

void DemarreDepuisLanceur() {
    static bool variablesLues = false;
    static ULONGLONG echeanceLiaisonA = 0;
    if (!apiAmorcagePrete || !apiMondePrete || !primaryHandle
        || (contextesComptesDemandes && !apiComptesPrete)) {
        return;
    }
    const auto maintenant = GetTickCount64();
    if (!echeanceLiaisonA) echeanceLiaisonA = maintenant + DELAI_LIAISON_MS;
    const bool liaisonA = ParametresLiaisonPrimaire() != nullptr;
    if (!liaisonA && (hotAttachActif || maintenant < echeanceLiaisonA)) return;

    if (!variablesLues) {
        variablesLues = true;
        ReadHostSecondarySessionsFromEnv();
        if (!liaisonA) {
            AcquireSRWLockExclusive(&verrouHotAttach);
            for (int s = 1; s < MAX_SESSIONS; ++s) {
                SecureZeroMemory(parametresLanceurSessions[s].valeurs.data(), sizeof(parametresLanceurSessions[s].valeurs));
                parametresLanceurSessions[s].pret = false;
                if (HoteUnityNeutre() && s < nombreSessionsCibles) amorcages[s].etat = EtatAmorcage::AArreter;
            }
            ReleaseSRWLockExclusive(&verrouHotAttach);
            LibereParametresPrimaires();
            Log("session=primary_link_unavailable");
            return;
        }
    }

    if (HoteUnityNeutre()) ImportRequestedAccounts(maintenant);

    // Serialize startup so only one session binds or composes at a time.
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        const auto e = amorcages[s].etat.load(std::memory_order_acquire);
        if (e == EtatAmorcage::Liaison || e == EtatAmorcage::AttenteInterface
            || e == EtatAmorcage::Composition || e == EtatAmorcage::AArreter) {
            return;
        }
    }

    int prochaine = -1;
    std::array<std::array<char, 256>, 5> valeursCopie{};
    AcquireSRWLockExclusive(&verrouHotAttach);
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (parametresLanceurSessions[s].pret && !parametresLanceurSessions[s].tente
            && amorcages[s].etat == EtatAmorcage::Disponible) {
            prochaine = s;
            valeursCopie = parametresLanceurSessions[s].valeurs;
            parametresLanceurSessions[s].tente = true;
            parametresLanceurSessions[s].pret = false;
            SecureZeroMemory(parametresLanceurSessions[s].valeurs.data(), sizeof(parametresLanceurSessions[s].valeurs));
            break;
        }
    }
    ReleaseSRWLockExclusive(&verrouHotAttach);
    if (prochaine < 0) {
        if (!hotAttachActif && !HoteUnityNeutre()) LibereParametresPrimaires();
        return;
    }
    erreursSessionFermee[prochaine].store(nullptr, std::memory_order_release);
    if (amorcages[prochaine].referenceErreur) {
        vueApi.release(amorcages[prochaine].referenceErreur);
        amorcages[prochaine].referenceErreur = nullptr;
    }

    const char* champs[]{"port", "name", "release", "instanceId", "hash"};
    bool complet = true;
    void* reference = nullptr;
    bool lance = false;
    __try {
        void* parametres = pointeurApi.alloueObjet(apiAmorcage.classeParametres);
        reference = parametres ? vueApi.keep(parametres, false) : nullptr;
        if (reference) {
            void* exception = nullptr;
            pointeurApi.appelle(vueApi.method(apiAmorcage.classeParametres, ".ctor", 0), parametres, nullptr, &exception);
            for (size_t i = 0; i < 5 && complet && !exception; ++i) {
                void* champ = api.classGetFieldFromName(apiAmorcage.classeParametres, champs[i]);
                if (!champ) {
                    complet = false;
                } else if (i == 0 || i == 3) {
                    char* fin = nullptr;
                    const long nombre = std::strtol(valeursCopie[i].data(), &fin, 10);
                    complet = fin && *fin == '\0' && nombre > 0 && (i != 0 || nombre <= 65535);
                    if (complet) {
                        const int entier = static_cast<int>(nombre);
                        apiAmorcage.ecritChamp(parametres, champ, const_cast<int*>(&entier));
                    }
                } else {
                    apiAmorcage.ecritReference(parametres, champ, apiAmorcage.chaine(valeursCopie[i].data()));
                }
            }
            lance = complet && !exception && DemarreLiaisonSecondaire(prochaine, parametres);
        }
    } __finally {
        SecureZeroMemory(valeursCopie.data(), sizeof(valeursCopie));
        if (reference) vueApi.release(reference);
    }
    char msg[96]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "session=%s session=%c",
                lance ? "launcher_auth_forwarded" : "launcher_auth_rejected",
                LettreSession(prochaine));
    if (lance) LogVerbose(msg);
    else Log(msg);
    if (!lance && HoteUnityNeutre()) amorcages[prochaine].etat = EtatAmorcage::AArreter;
}


bool ConstruitObjet(void*& objet, void* classe, const void* constructeur, const char* nom) {
    objet = pointeurApi.alloueObjet(classe);
    if (!objet) {
        return false;
    }
    void* arguments[]{apiAmorcage.chaine(nom)};
    void* exception = nullptr;
    pointeurApi.appelle(constructeur, objet, arguments, &exception);
    return !exception;
}


void* TypeUnity(void* classe) {
    return apiAmorcage.objetType(apiAmorcage.typeClasse(classe));
}


PreparationCompositeur PrepareCompositeurSecondaire(int s) {
    if (!EstSessionSecondaire(s)) return PreparationCompositeur::Refusee;
    auto& amorce = amorcages[s];
    if (!apiFabriqueEntitesPrete) {
        amorce.etape = "entity_renderer";
        return PreparationCompositeur::Refusee;
    }
    amorce.etape = "find_primary_ui";
    const auto source = ReadViewSource();
    if (!source) return PreparationCompositeur::Attendre;
    void* cameraA = source->camera;
    amorce.documentA = source->document;
    amorce.etape = "create_ui";
    void* exception = nullptr;
    if (!ConstruitObjet(exception, apiAmorcage.classeException, apiAmorcage.constructeurException,
                        "La session secondaire a interrompu sa composition.")) {
        return PreparationCompositeur::Refusee;
    }
    amorce.referenceErreur = vueApi.keep(exception, false);
    char nomUi[32]{};
    char nomCam[32]{};
    char nomComp[32]{};
    _snprintf_s(nomUi, sizeof(nomUi), _TRUNCATE, "Interface Dofus %c", LettreSession(s));
    _snprintf_s(nomCam, sizeof(nomCam), _TRUNCATE, "Camera Dofus %c", LettreSession(s));
    _snprintf_s(nomComp, sizeof(nomComp), _TRUNCATE, "Compositeur Dofus %c", LettreSession(s));
    if (!amorce.referenceErreur
        || !ConstruitObjet(amorce.objetInterface, apiAmorcage.classeObjet, apiAmorcage.constructeurObjet, nomUi)
        || !ConstruitObjet(amorce.objetCameraB, apiAmorcage.classeObjet, apiAmorcage.constructeurObjet, nomCam)) {
        return PreparationCompositeur::Refusee;
    }
    if (!PrepareViewGraphics(s, amorce, *source)) return PreparationCompositeur::Refusee;
    amorce.etape = "create_physics_scene";
    if (!OuvreMondeSecondaire(s, cameraA)) {
        return PreparationCompositeur::Refusee;
    }
    apiMonde.deplaceObjet(amorce.objetInterface, rendusSessions[s].scene, nullptr);
    apiMonde.deplaceObjet(amorce.objetCameraB, rendusSessions[s].scene, nullptr);
    if (apiMonde.sceneObjet(amorce.objetInterface, nullptr) != rendusSessions[s].scene
        || apiMonde.sceneObjet(amorce.objetCameraB, nullptr) != rendusSessions[s].scene
        || !VerifieMasquesObjetsDisjoints(s, cameraA, amorce.objetInterface)
        || !OuvreRacineVuesSecondaires(s)) {
        Log("world=culling_masks_overlap");
        return PreparationCompositeur::Refusee;
    }
    LogVerbose("world=culling_masks_disjoint");
    amorce.etape = "configure_document";
    ActivateViewGraphics(amorce);

    amorce.etape = "create_compositor";
    if (!ConstruitObjet(amorce.objetCompositeur, apiAmorcage.classeObjet, apiAmorcage.constructeurObjet, nomComp)) {
        return PreparationCompositeur::Refusee;
    }
    apiAmorcage.activeObjet(amorce.objetCompositeur, false, nullptr);
    amorce.compositeur = apiAmorcage.ajouteComposant(amorce.objetCompositeur,
                                                     TypeUnity(apiSession.classeCompositeur), nullptr);
    if (!InstanceVivante(amorce.compositeur, apiSession.classeCompositeur)) {
        return PreparationCompositeur::Refusee;
    }
    apiAmorcage.conserveObjet(amorce.objetCompositeur, nullptr);
    amorce.echeance = GetTickCount64() + DELAI_COMPOSITION_MS;
    amorce.etat = EtatAmorcage::Composition;
    amorce.etape = "activate_compositor";
    apiAmorcage.activeObjet(amorce.objetCompositeur, true, nullptr);
    return amorce.etat == EtatAmorcage::Composition || amorce.etat == EtatAmorcage::EnService
        ? PreparationCompositeur::Demarree : PreparationCompositeur::Refusee;
}


bool RaccordeCompositeurSecondaire(int s, void* compositeur, void* progression) {
    if (!EstSessionSecondaire(s)) return false;
    auto& amorce = amorcages[s];
    if (amorce.etat != EtatAmorcage::Composition || !progression) {
        return false;
    }
    amorce.etape = "attach_compositor";
    amorce.progression = ReferenceField(progression, api.objectGetClass(progression), symbols::Session_LoadingScreenProgressField);
    if (vueApi.isAlive(amorce.progression, nullptr)) {
        void* canvas = apiAmorcage.litComposant(amorce.progression, TypeUnity(apiAmorcage.classeCanvas), nullptr);
        if (!InstanceVivante(canvas, apiAmorcage.classeCanvas)) {
            return false;
        }
        apiAmorcage.cameraCanvas(canvas, amorce.cameraB, nullptr);
        apiAmorcage.modeCanvas(canvas, 1, nullptr); // ScreenSpaceCamera
        if (mondes[s].cree && SceneDisponible(rendusSessions[s].scene)
            && apiMonde.sceneObjet(amorce.progression, nullptr) != rendusSessions[s].scene) {
            apiMonde.deplaceObjet(amorce.progression, rendusSessions[s].scene, nullptr);
        }
    }
    if (!EnregistreSessionSecondaire(s, compositeur, amorce.documentA, amorce.documentB, amorce.lien)) {
        return false;
    }
    amorce.etape = "open_window";
    void* cameraA = vueApi.target(rendusSessions[0].camera);
    return OuvreVue(s, compositeur, cameraA,
                    apiSession.reglagesDocument(amorce.documentA, nullptr), amorce.cameraB, amorce.panneauB);
}


void ArreteAmorcage(int s) {
    if (!EstSessionSecondaire(s)) return;
    // Flush account and character settings while the session services are still available.
    SauvegardeOptionsSessionFermee(s);
    for (auto& cont : conteneursOptionsSessions[s]) {
        if (cont.reference) {
            vueApi.release(cont.reference);
            cont.reference = nullptr;
        }
        for (auto& opt : cont.options) {
            if (opt.reference) vueApi.release(opt.reference);
        }
        cont.options.clear();
    }
    auto& amorce = amorcages[s];
    amorce.etat = EtatAmorcage::Termine;
    if (amorce.referenceErreur) {
        erreursSessionFermee[s].store(vueApi.target(amorce.referenceErreur), std::memory_order_release);
    }
    // Remove only this panel's keys before detaching its UI. After WM_CLOSE, the view
    // handle may be gone, but PanelSettings still exposes the panel.
    void* panneauFerme = PanneauSecondaireCourant(s);
    if (!panneauFerme && pointeurApiPret && vueApi.isAlive(amorce.panneauB, nullptr)
        && InstanceVivante(amorce.panneauB, vueApi.panelClass)) {
        void* candidat = pointeurApi.panneau(amorce.panneauB, nullptr);
        if (candidat) {
            bool partageAvecAutre = false;
            for (int k = 1; k < MAX_SESSIONS; ++k) {
                if (k != s && PanneauSecondaireCourant(k) == candidat) {
                    partageAvecAutre = true;
                    break;
                }
            }
            if (!partageAvecAutre) panneauFerme = candidat;
        }
    }
    const std::uint32_t retires = panneauFerme ? PurgeDictionnairesVisualElementPanneau(panneauFerme) : 0;
    {
        char msgPv[112]{};
        _snprintf_s(msgPv, sizeof(msgPv), _TRUNCATE,
                    "session=ui_cache_purged session=%c panel=%d removed=%u",
                    LettreSession(s), panneauFerme ? 1 : 0, retires);
        LogVerbose(msgPv);
    }
    if (vues[s].textureHandle) {
        LibereVue(s);
    }
    CoupeAudioSessionFermee(s);
    LibereClavier(s);
    for (void* objet : {amorce.objetCompositeur, amorce.objetInterface, amorce.objetCameraB, amorce.progression}) {
        if (vueApi.isAlive(objet, nullptr)) {
            apiAmorcage.activeObjet(objet, false, nullptr);
            vueApi.detruitObjet(objet, nullptr);
        }
    }
    if (amorce.viewportHandle) {
        vueApi.release(amorce.viewportHandle);
        amorce.viewportHandle = nullptr;
    }
    if (eowSecondaires[s]) {
        vueApi.release(eowSecondaires[s]);
        eowSecondaires[s] = nullptr;
    }
    if (gphSecondaires[s]) {
        vueApi.release(gphSecondaires[s]);
        gphSecondaires[s] = nullptr;
    }
    if (exuSecondaires[s]) {
        vueApi.release(exuSecondaires[s]);
        exuSecondaires[s] = nullptr;
    }
    if (regenVieHhSessions[s]) {
        vueApi.release(regenVieHhSessions[s]);
        regenVieHhSessions[s] = nullptr;
    }
    if (snapshotTuGlobales[s]) {
        vueApi.release(snapshotTuGlobales[s]);
        snapshotTuGlobales[s] = nullptr;
    }
    drapeauRefractionTu[s] = 0;
    LibereFileReseauDifferee(s);
    cameraEowUnifiee[s] = false;
    FermeMondeSecondaire(s);
    LibereFabriquesEntites(s);
    for (void* asset : {amorce.panneauB, amorce.texture}) {
        if (vueApi.isAlive(asset, nullptr)) {
            vueApi.detruitObjet(asset, nullptr);
        }
    }
    if (amorce.lien) {
        apiSession.fermeLien(amorce.lien, nullptr);
    }
    if (HoteUnityNeutre()) SignaleFermetureHoteUnityNeutre(s);
    OnSessionSlotClosed(s);
    for (void* handle : {amorce.referenceLien, amorce.referenceTache}) {
        if (handle) {
            vueApi.release(handle);
        }
    }
    amorce.referenceLien = nullptr;
    amorce.referenceTache = nullptr;

    // Unpublish the session before releasing its strong references.
    if (optionsSecondaires) {
        InterlockedExchangePointer(&optionsSecondaires[s - 1].bus, nullptr);
        InterlockedExchangePointer(&optionsSecondaires[s - 1].parentVues, nullptr);
        ReinitialiseOptionsSession(s);
    }
    // Pinned UI roots and layers keep the entire closed scene reachable.
    if (referenceParentVues[s]) {
        vueApi.release(referenceParentVues[s]);
        referenceParentVues[s] = nullptr;
    }
    LibereCalquesSecondaires(s);
    sessionsPubliees[s].store(nullptr, std::memory_order_release);
    for (void*& ref : sessionsSecondaires[s].references) {
        if (ref) {
            vueApi.release(ref);
            ref = nullptr;
        }
    }
    sessionsSecondaires[s].compositeur = nullptr;
    sessionsSecondaires[s].bus = nullptr;
    sessionsSecondaires[s].lien = nullptr;
    sessionsSecondaires[s].racine = nullptr;
    sessionsSecondaires[s].documentA = nullptr;
    sessionsSecondaires[s].documentB = nullptr;

    // Boehm scans the DLL's data segment conservatively. Clear stale pointers even
    // outside hot attach so the compositor and its service registry can be collected.
    amorce.echeance = 0;
    amorce.prochainEssaiInterface = 0;
    amorce.lien = nullptr;
    amorce.tache = {};
    amorce.objetInterface = nullptr;
    amorce.objetCameraB = nullptr;
    amorce.objetCompositeur = nullptr;
    amorce.compositeur = nullptr;
    amorce.documentA = nullptr;
    amorce.documentB = nullptr;
    amorce.cameraB = nullptr;
    amorce.panneauB = nullptr;
    amorce.texture = nullptr;
    amorce.progression = nullptr;
    amorce.etape = nullptr;

    // A later launch can reuse the slot once its previous parameters are cleared.
    if (hotAttachActif.load(std::memory_order_acquire)) {
        AcquireSRWLockExclusive(&verrouHotAttach);
        SecureZeroMemory(parametresLanceurSessions[s].valeurs.data(), sizeof(parametresLanceurSessions[s].valeurs));
        parametresLanceurSessions[s].pret = false;
        parametresLanceurSessions[s].tente = false;
        amorce.etat.store(EtatAmorcage::Disponible, std::memory_order_release);
        ReleaseSRWLockExclusive(&verrouHotAttach);
    }

    char msg[80]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "session=closed session=%c", LettreSession(s));
    Log(msg);
}


void AvanceAmorcage(void* compositeur) {
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        auto& amorce = amorcages[s];
        if (compositeur == amorce.compositeur && amorce.etat == EtatAmorcage::Composition) {
            if (void* champ = api.classGetFieldFromName(apiSession.classeCompositeur, "isRunning")) {
                bool enService = false;
                api.fieldGetValue(compositeur, champ, &enService);
                if (enService && sessionsPubliees[s].load(std::memory_order_acquire) && vues[s].window) {
                    amorce.etat = EtatAmorcage::EnService;
                    char msg[96]{};
                    _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                                "session=ready session=%c", LettreSession(s));
                    Log(msg);
                }
            }
            return;
        }
    }
    if (compositeur != vueApi.target(primaryHandle)) {
        return;
    }
    const auto maintenant = GetTickCount64();
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        auto& amorce = amorcages[s];
        if (amorce.etat == EtatAmorcage::Disponible || amorce.etat == EtatAmorcage::Termine) {
            continue;
        }
        if (amorce.etat == EtatAmorcage::Liaison) {
            amorce.etape = "open_link";
            const int etat = apiAmorcage.etatTache(&amorce.tache, nullptr);
            if (etat == 0 && maintenant < amorce.echeance) {
                continue;
            }
            if (etat != 0) {
                apiAmorcage.resultatTache(&amorce.tache, nullptr);
                if (amorce.referenceTache) {
                    vueApi.release(amorce.referenceTache);
                    amorce.referenceTache = nullptr;
                }
                if (apiSession.lienOuvert(amorce.lien, nullptr)) {
                    LogVerbose("session=link_opened");
                    amorce.etat = EtatAmorcage::AttenteInterface;
                    amorce.echeance = maintenant + DELAI_COMPOSITION_MS;
                }
            }
            if (amorce.etat == EtatAmorcage::Liaison) {
                Log("session=link_failed");
                amorce.etat = EtatAmorcage::AArreter;
            }
        }
        if (amorce.etat == EtatAmorcage::AttenteInterface) {
            if (maintenant >= amorce.echeance) {
                Log("session=primary_ui_unavailable");
            } else {
                if (maintenant < amorce.prochainEssaiInterface) continue;
                amorce.prochainEssaiInterface = maintenant + 100;
                if (PrepareCompositeurSecondaire(s) != PreparationCompositeur::Refusee) continue;
                Log("session=composition_rejected");
            }
            amorce.etat = EtatAmorcage::AArreter;
        }
        if (amorce.etat == EtatAmorcage::AArreter
            || (amorce.etat == EtatAmorcage::Composition && maintenant >= amorce.echeance)
            || ((amorce.etat == EtatAmorcage::Composition || amorce.etat == EtatAmorcage::EnService)
                && sessionsPubliees[s].load(std::memory_order_acquire) && !vues[s].textureHandle)) {
            ArreteAmorcage(s);
        }
    }
}


void AssocieFournisseurChat(void* fournisseur, int s) {
    if (!EstSessionSecondaire(s) || !fournisseur || api.objectGetClass(fournisseur) != apiSession.classeFournisseurChat) {
        return;
    }
    AcquireSRWLockExclusive(&verrouChat);
    FournisseurChatSession* disponible = nullptr;
    for (auto& entree : fournisseursChat) {
        void* objet = entree.reference ? vueApi.target(entree.reference) : nullptr;
        if (objet == fournisseur) {
            entree.session = s;
            ReleaseSRWLockExclusive(&verrouChat);
            return;
        }
        if (!objet && !disponible) {
            disponible = &entree;
        }
    }
    bool enregistre = false;
    if (disponible) {
        if (disponible->reference) {
            vueApi.release(disponible->reference);
        }
        disponible->reference = vueApi.keepWeak(fournisseur, false);
        disponible->session = s;
        enregistre = disponible->reference != nullptr;
    }
    if (!enregistre) {
        chatSansProprietaire.store(true, std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&verrouChat);
}


int SessionFournisseurChat(void* fournisseur) {
    int session = 0;
    AcquireSRWLockShared(&verrouChat);
    for (const auto& entree : fournisseursChat) {
        if (entree.reference && vueApi.target(entree.reference) == fournisseur) {
            session = entree.session;
            break;
        }
    }
    ReleaseSRWLockShared(&verrouChat);
    return session;
}


void* EcranAvecRacine(void* (*original)(const void*), const void* methode, void* racine) {
    void* ancienne = racineChargementCourante;
    racineChargementCourante = racine;
    void* resultat = nullptr;
    __try {
        resultat = original(methode);
    } __finally {
        racineChargementCourante = ancienne;
    }
    return resultat;
}


std::uintptr_t AppelInterface(AppelSession appel, void* argument, void* proprietaire,
                             const void* original, const void* methode) {
    if (appel == AppelSession::CalqueRacineVue) {
        void* calque = reinterpret_cast<void* (*)(void*, const void*)>(original)(argument, methode);
        if (calque && proprietaire && apiInterfacePrete && optionsSecondaires) {
            void* busProprio = ReferenceField(proprietaire, api.objectGetClass(proprietaire), symbols::Ui_ViewHubBusField);
            if (busProprio) {
                for (int s = 1; s < MAX_SESSIONS; ++s) {
                    auto* opt = &optionsSecondaires[s - 1];
                    void* bus = InterlockedCompareExchangePointer(&opt->bus, nullptr, nullptr);
                    if (!bus || bus != busProprio) continue;
                    const auto* disposition = static_cast<const DispositionInterface*>(
                        InterlockedCompareExchangePointer(&opt->disposition, nullptr, nullptr));
                    if (!disposition) break;
                    for (size_t i = 0; i < disposition->originaux.size(); ++i) {
                        if (disposition->originaux[i] == calque) {
                            if (!calqueDefautBObserve.exchange(true, std::memory_order_relaxed)) {
                                LogVerbose("ui=default_layer_attached");
                            }
                            return reinterpret_cast<std::uintptr_t>(disposition->calques[i]);
                        }
                    }
                    break;
                }
            }
        }
        return reinterpret_cast<std::uintptr_t>(calque);
    }
    const bool surThreadUnity = apiInterfacePrete && proprietaire && GetCurrentThreadId() == mainThread;
    const unsigned serviceIdx = static_cast<unsigned>(appel) - static_cast<unsigned>(AppelSession::RacineCalques);
    if (surThreadUnity && serviceIdx < apiInterface.services.size()) {
        const auto& service = apiInterface.services[serviceIdx];
        void* bus = nullptr;
        if (api.objectGetClass(proprietaire) == service.classe) api.fieldGetValue(proprietaire, service.champBus, &bus);
        if (bus) {
            for (int s = 1; s < MAX_SESSIONS; ++s) {
                const auto* session = sessionsPubliees[s].load(std::memory_order_acquire);
                if (session && bus == session->bus) {
                    if (appel == AppelSession::DocumentInfobulles && apiInterface.viewportCameraField
                        && apiInterface.viewportApplyRect && apiInterface.viewportLayoutBars) {
                        // This callback runs before the controller assigns its camera and creates the masks.
                        // Defer all layout work until the view update on the Unity thread.
                        auto& handle = amorcages[s].viewportHandle;
                        if (handle) vueApi.release(handle);
                        handle = vueApi.keepWeak(proprietaire, false);
                        vues[s].viewportPending = handle != nullptr;
                    }
                    if (appel != AppelSession::RacineCalques) return reinterpret_cast<std::uintptr_t>(session->documentB);
                    if (!racineCalquesBObservee) {
                        racineCalquesBObservee = true;
                        LogVerbose("ui=layer_root_attached");
                    }
                    return reinterpret_cast<std::uintptr_t>(session->racine);
                }
            }
        }
    }
    if (appel == AppelSession::RacineCalques) {
        return reinterpret_cast<std::uintptr_t (*)(void*, const void*)>(original)(argument, methode);
    }
    return reinterpret_cast<std::uintptr_t (*)(const void*)>(original)(methode);
}


static bool IsShopOrBakConfirmation(void* loader, void* loaderClass, void* hubClass) {
    if (!hubClass || std::strcmp(api.classGetName(hubClass), symbols::Ui_ViewHubClass) != 0) return false;
    void* viewIdField = api.classGetFieldFromName(loaderClass, symbols::Ui_ViewLoaderIdField);
    if (!viewIdField) return false;

    constexpr std::int32_t shopConfirmPurchase = 2;
    constexpr std::int32_t webBakPopup = 8;
    std::int32_t viewId = -1; // frk.TradeUi on the gmg hub.
    api.fieldGetValue(loader, viewIdField, &viewId);
    return viewId == shopConfirmPurchase || viewId == webBakPopup;
}


void ChargeVueAvecCalque(void* chargeur, void* asset, const void* original, const void* methode) {
    void* hub = nullptr;
    void* popupLayerField = nullptr;
    const DispositionInterface* disposition = nullptr;
    int session = SESSION_INDETERMINEE;
    if (apiInterfacePrete && chargeur && GetCurrentThreadId() == mainThread) {
        void* classe = api.objectGetClass(chargeur);
        hub = ReferenceField(chargeur, classe, symbols::Ui_ViewLoaderHubField);
        void* hubClass = hub ? api.objectGetClass(hub) : nullptr;
        void* bus = hub ? ReferenceField(hub, hubClass, symbols::Ui_ViewHubBusField) : nullptr;
        session = SessionDuBusVisuel(bus);
        if (EstSessionValide(session) && IsShopOrBakConfirmation(chargeur, classe, hubClass)) {
            popupLayerField = api.classGetFieldFromName(classe, symbols::Ui_ViewLoaderPopupLayerField);
        }
        if (EstSessionSecondaire(session)) {
            auto* opt = OptionsDeSession(session);
            disposition = opt ? static_cast<const DispositionInterface*>(
                InterlockedCompareExchangePointer(&opt->disposition, nullptr, nullptr)) : nullptr;
            void* champCalque = api.classGetFieldFromName(classe, symbols::Ui_ViewLoaderPopupLayerField);
            void* calque = nullptr;
            if (champCalque) api.fieldGetValue(chargeur, champCalque, &calque);
            if (calque && disposition) {
                const auto trouve = std::find(disposition->originaux.begin(), disposition->originaux.end(), calque);
                if (trouve != disposition->originaux.end()) {
                    const size_t index = static_cast<size_t>(trouve - disposition->originaux.begin());
                    apiAmorcage.ecritReference(chargeur, champCalque, disposition->calques[index]);
                    if (!calqueExpliciteBObserve) {
                        calqueExpliciteBObserve = true;
                        LogVerbose("ui=explicit_view_layer_attached");
                    }
                }
            }
        }
    }
    static thread_local int profondeurUiLoad = 0;
    const bool surThreadUnity = GetCurrentThreadId() == mainThread;
    const bool compteUiLoad = surThreadUnity && profondeurUiLoad == 0;
    const std::uint64_t tUiLoad = (compteUiLoad || (surThreadUnity && PerfActif())) ? PerfHorloge() : 0;
    if (surThreadUnity) ++profondeurUiLoad;
    const auto avant = EntreContexteVisuel(session);
    __try {
        if (popupLayerField) {
            // WebBase opens on RootPopup before character options load. Its dialogs would
            // appear behind it on RootMedium. Set the layer before the loader caches the view.
            constexpr std::size_t rootPopupIndex = 6;
            void* popupLayer = disposition ? disposition->calques[rootPopupIndex] : nullptr;
            if (session == 0 && ActiveLayerSlot() == 0) {
                pointeurApi.litStatique(apiInterface.champsCalques[rootPopupIndex], &popupLayer);
            }
            if (popupLayer) apiAmorcage.ecritReference(chargeur, popupLayerField, popupLayer);
        }
        reinterpret_cast<void (*)(void*, void*, const void*)>(original)(chargeur, asset, methode);
    } __finally {
        QuitteContexteVisuel(avant);
        if (GetCurrentThreadId() == mainThread && profondeurUiLoad > 0) --profondeurUiLoad;
        if (compteUiLoad) PerfAjouteSection(SectionPerf::UiLoad, tUiLoad);
        if (tUiLoad && PerfActif() && GetCurrentThreadId() == mainThread) {
            char detail[96]{};
            const char* hubName = hub ? api.classGetName(api.objectGetClass(hub)) : "?";
            std::int32_t viewId = -1;
            if (chargeur) {
                void* cls = api.objectGetClass(chargeur);
                if (void* idField = api.classGetFieldFromName(cls, symbols::Ui_ViewLoaderIdField)) {
                    api.fieldGetValue(chargeur, idField, &viewId);
                }
            }
            _snprintf_s(detail, sizeof(detail), _TRUNCATE, "%s:%d", hubName ? hubName : "?", viewId);
            PerfNoteOperationLente("ui_load", session, detail, tUiLoad, 10);
        }
    }
    if (EstSessionSecondaire(session) && !gestionnaireWidgetsBObserve && apiInterface.champGestionnaireWidgets
        && apiInterface.panneauVisuel && api.objectGetClass(hub) == apiInterface.classeGestionnaireWidgets) {
        void* widgets = nullptr;
        api.fieldGetValue(hub, apiInterface.champGestionnaireWidgets, &widgets);
        void* element = widgets ? ReferenceField(widgets, api.objectGetClass(widgets), symbols::Ui_WidgetsRootElementField) : nullptr;
        void* panneau = element ? apiInterface.panneauVisuel(element, nullptr) : nullptr;
        if (panneau) {
            gestionnaireWidgetsBObserve = true;
            LogVerbose(panneau == PanneauSecondaireCourant(session) ? "ui=widgets_in_session_panel"
                                                                    : "ui=widgets_in_other_panel");
        }
    }
}


int SessionParentDeVue(void* interfaceVue, void** outParent) {
    if (outParent) *outParent = nullptr;
    if (!apiInstancesVuesPrete || !interfaceVue || !optionsSecondaires) return SESSION_INDETERMINEE;
    void* classe = api.objectGetClass(interfaceVue);
    if (void* calque = ReferenceField(interfaceVue, classe, symbols::Ui_ViewLayerBackingField)) {
        for (int s = 1; s < MAX_SESSIONS; ++s) {
            auto* opt = &optionsSecondaires[s - 1];
            const auto* disposition = static_cast<const DispositionInterface*>(
                InterlockedCompareExchangePointer(&opt->disposition, nullptr, nullptr));
            if (!disposition) continue;
            for (void* possede : disposition->calques) {
                if (calque == possede) {
                    if (outParent) *outParent = InterlockedCompareExchangePointer(&opt->parentVues, nullptr, nullptr);
                    return s;
                }
            }
            for (void* orig : disposition->originaux) {
                if (calque == orig) return 0;
            }
        }
        return SESSION_INDETERMINEE;
    }
    const void* litBus = vueApi.method(classe, symbols::Ui_ViewBusGetterMethod, 0);
    void* exception = nullptr;
    void* bus = litBus ? pointeurApi.appelle(litBus, interfaceVue, nullptr, &exception) : nullptr;
    if (!bus || exception) return SESSION_INDETERMINEE;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        auto* opt = &optionsSecondaires[s - 1];
        if (bus == InterlockedCompareExchangePointer(&opt->bus, nullptr, nullptr)) {
            if (outParent) *outParent = InterlockedCompareExchangePointer(&opt->parentVues, nullptr, nullptr);
            return s;
        }
    }
    return 0;
}


void ActiveVueAvecParent(void* instance, const void* original, const void* methode) {
    void* precedent = parentPendantActivation;
    void* parent = nullptr;
    int session = SessionParentDeVue(instance, &parent);
    parentPendantActivation = parent;
    if (parentPendantActivation && !activationPrefabsBObservee.exchange(true, std::memory_order_relaxed)) {
        LogVerbose("ui=view_activated_with_parent");
    }
    if (!MondeSecondaireActif() || GetCurrentThreadId() != mainThread) {
        session = SESSION_INDETERMINEE;
    }
    const bool surThreadUnity = GetCurrentThreadId() == mainThread;
    static thread_local int profondeurActiveVue = 0;
    const bool compteUi = surThreadUnity && profondeurActiveVue == 0;
    const std::uint64_t tUi = (compteUi || (surThreadUnity && PerfActif())) ? PerfHorloge() : 0;
    if (surThreadUnity) ++profondeurActiveVue;
    const auto avant = EntreContexteVisuel(session);
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(instance, methode);
    } __finally {
        QuitteContexteVisuel(avant);
        parentPendantActivation = precedent;
        if (surThreadUnity && profondeurActiveVue > 0) --profondeurActiveVue;
        if (compteUi) PerfAjouteSection(SectionPerf::UiLoad, tUi);
        if (tUi && surThreadUnity && PerfActif()) {
            const char* nomVue = instance ? api.classGetName(api.objectGetClass(instance)) : "?";
            PerfNoteOperationLente("ui_activate", session, nomVue, tUi, 10);
        }
    }
}


void* ParentPrefab(void* explicite) {
    if (explicite) return explicite;
    if (parentPendantActivation && !parentPrefabBObserve.exchange(true, std::memory_order_relaxed)) {
        LogVerbose("ui=parent_forwarded_to_ctor");
    }
    return parentPendantActivation;
}


std::uintptr_t CreePrefabVue(ParametresInstance* parametres, void* source, const void* original, const void* methode) {
    void* parent = parametres ? parametres->parent : nullptr;
    int sessionSecondaireVue = 0;
    if (apiInstancesVuesPrete && parent && optionsSecondaires && GetCurrentThreadId() == mainThread) {
        for (int s = 1; s < MAX_SESSIONS; ++s) {
            void* racine = InterlockedCompareExchangePointer(&optionsSecondaires[s - 1].parentVues, nullptr, nullptr);
            if (!racine) continue;
            if (parent == racine) {
                if (!mondes[s].cree || !vueApi.isAlive(parent, nullptr) || !vueApi.isAlive(amorcages[s].cameraB, nullptr)) {
                    apiAmorcage.leveException(vueApi.target(amorcages[s].referenceErreur));
                    return 0;
                }
                sessionSecondaireVue = s;
                break;
            }
        }
        if (!sessionSecondaireVue && MondeSecondaireActif() && vueApi.isAlive(parent, nullptr)) {
            void* objetParent = apiMonde.objetComposant(parent, nullptr);
            if (objetParent) {
                sessionSecondaireVue = SessionDeScene(apiMonde.sceneObjet(objetParent, nullptr));
            }
        }
    }
    const std::uint64_t tPrefab = (GetCurrentThreadId() == mainThread && PerfActif()) ? PerfHorloge() : 0;
    void* resultat = reinterpret_cast<void* (*)(ParametresInstance*, void*, const void*)>(original)(parametres, source, methode);
    if (tPrefab) {
        const char* nomSource = source ? api.classGetName(api.objectGetClass(source)) : "?";
        PerfNoteOperationLente("prefab_inst", sessionSecondaireVue, nomSource, tPrefab, 15);
    }
    if (sessionSecondaireVue >= 1 && resultat) RaccordeInstanceVue(sessionSecondaireVue, resultat);
    return reinterpret_cast<std::uintptr_t>(resultat);
}


int EntierParametre(void* parametres, const char* nom) {
    int valeur = 0;
    if (void* champ = api.classGetFieldFromName(apiAmorcage.classeParametres, nom)) {
        api.fieldGetValue(parametres, champ, &valeur);
    }
    return valeur;
}


void LibereParametresPrimaires() {
    AcquireSRWLockExclusive(&verrouParametresPrimaires);
    if (parametresPrimaires.travailleur) vueApi.release(parametresPrimaires.travailleur);
    if (parametresPrimaires.parametres) vueApi.release(parametresPrimaires.parametres);
    parametresPrimaires = {};
    ReleaseSRWLockExclusive(&verrouParametresPrimaires);
}


std::uintptr_t AppelParametresLiaison(void* argument, void* travailleur, AppelSession appel,
                                     const void* original, const void* methode) {
    if (appel == AppelSession::ValideParametresLiaison) {
        const bool valide = reinterpret_cast<bool (*)(void*, const void*)>(original)(argument, methode);
        if (valide && parametresLiaisonCourante && !*parametresLiaisonCourante) {
            *parametresLiaisonCourante = vueApi.keep(argument, false);
        }
        return valide;
    }

    const auto connexion = reinterpret_cast<void* (*)(int, const void*)>(original);
    const int source = static_cast<int>(reinterpret_cast<std::uintptr_t>(argument));
    const bool observeHote = ValidationMoteurNeutre();
    const bool aHotAttach = hotAttachActif || GetEnvironmentVariableA(GetHostConfig().hotAttachEnvVarA, nullptr, 0) != 0;
    const bool aSecondaire = observeHote || aHotAttach || HasExtraSecondarySessionEnv();
    if (!ready.load(std::memory_order_acquire) || !apiAmorcagePrete || !travailleur || !aSecondaire) {
        return reinterpret_cast<std::uintptr_t>(connexion(source, methode));
    }

    // The source constructor leaves m_parameters empty. Read the value validated
    // by Connect on the thread opening this connection.
    void* capture = nullptr;
    void** precedente = parametresLiaisonCourante;
    parametresLiaisonCourante = &capture;
    void* client = nullptr;
    __try {
        client = connexion(source, methode);
        if (client && capture) {
            AcquireSRWLockExclusive(&verrouParametresPrimaires);
            void* lien = nullptr;
            pointeurApi.litStatique(apiSession.lienPrimaireStatique, &lien);
            const bool toujoursSecondaire = observeHote || hotAttachActif
                || GetEnvironmentVariableA(GetHostConfig().hotAttachEnvVarA, nullptr, 0) != 0
                || HasExtraSecondarySessionEnv();
            if (lien && ReferenceField(lien, apiSession.classeLien, "m_worker") == travailleur
                && !parametresPrimaires.travailleur && toujoursSecondaire) {
                if (void* reference = vueApi.keepWeak(travailleur, false)) {
                    parametresPrimaires = {reference, capture};
                    capture = nullptr;
                    LogVerbose("session=primary_params_received");
                }
            }
            ReleaseSRWLockExclusive(&verrouParametresPrimaires);
        }
    } __finally {
        parametresLiaisonCourante = precedente;
        if (capture) vueApi.release(capture);
    }
    return reinterpret_cast<std::uintptr_t>(client);
}


void* ParametresLiaisonPrimaire() {
    void* lienA = nullptr;
    pointeurApi.litStatique(apiSession.lienPrimaireStatique, &lienA);
    if (!lienA || !apiSession.lienOuvert(lienA, nullptr)) {
        return nullptr;
    }
    void* travailleurA = ReferenceField(lienA, apiSession.classeLien, "m_worker");
    if (!travailleurA) return nullptr;
    if (void* explicites = ReferenceField(travailleurA, api.objectGetClass(travailleurA), "m_parameters")) return explicites;

    AcquireSRWLockShared(&verrouParametresPrimaires);
    void* observes = parametresPrimaires.travailleur && vueApi.target(parametresPrimaires.travailleur) == travailleurA
        ? vueApi.target(parametresPrimaires.parametres) : nullptr;
    ReleaseSRWLockShared(&verrouParametresPrimaires);
    return observes;
}


bool ParametresDistincts(void* parametres) {
    void* parametresA = ParametresLiaisonPrimaire();
    void* classe = apiAmorcage.classeParametres;
    if (!parametresA || parametres == parametresA || !apiAmorcage.parametresValides(parametres, nullptr)) {
        return false;
    }
    const int portA = EntierParametre(parametresA, "port");
    const int portB = EntierParametre(parametres, "port");
    const int idA = EntierParametre(parametresA, "instanceId");
    const int idB = EntierParametre(parametres, "instanceId");
    if (portB <= 0 || portB > 65535 || (portB == portA && idB == idA)) {
        return false;
    }
    for (const char* champ : {"name", "release"}) {
        void* premier = ReferenceField(parametresA, classe, champ);
        void* second = ReferenceField(parametres, classe, champ);
        if (!premier || !second || !apiAmorcage.chainesEgales(premier, second, nullptr)) {
            return false;
        }
    }
    void* premier = ReferenceField(parametresA, classe, "hash");
    void* second = ReferenceField(parametres, classe, "hash");
    return premier && second && !apiAmorcage.chainesEgales(premier, second, nullptr);
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
