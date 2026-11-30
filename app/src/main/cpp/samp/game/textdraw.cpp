#include "../main.h"
#include "game.h"
#include "util.h"
#include "RW/RenderWare.h"
#include "../gui/gui.h"
#include "Models/ModelInfo.h"
#include "../net/custommodels.h"
#include <strings.h>

extern UI* pUI;
extern CSnapShotHelper* pSnapShotHelper;

extern uintptr_t TextDrawTexture[];

// 0.3.7
CTextDraw::CTextDraw(TEXT_DRAW_TRANSMIT* pTextDrawTransmit, const char* szText)
{
    memset(&m_TextDrawData, 0, sizeof(TEXT_DRAW_DATA));

    m_TextDrawData.fLetterWidth = pTextDrawTransmit->fLetterWidth;
    m_TextDrawData.fLetterHeight = pTextDrawTransmit->fLetterHeight;

    m_TextDrawData.dwLetterColor = pTextDrawTransmit->dwLetterColor;
    m_TextDrawData.byteUnk12 = 0;
    m_TextDrawData.byteCentered = pTextDrawTransmit->byteCenter;
    m_TextDrawData.byteBox = pTextDrawTransmit->byteBox;

    m_TextDrawData.fLineWidth = pTextDrawTransmit->fLineWidth;
    m_TextDrawData.fLineHeight = pTextDrawTransmit->fLineHeight;

    m_TextDrawData.dwBoxColor = pTextDrawTransmit->dwBoxColor;
    m_TextDrawData.byteProportional = pTextDrawTransmit->byteProportional;
    m_TextDrawData.dwBackgroundColor = pTextDrawTransmit->dwBackgroundColor;
    m_TextDrawData.byteShadow = pTextDrawTransmit->byteShadow;
    m_TextDrawData.byteOutline = pTextDrawTransmit->byteOutline;
    m_TextDrawData.byteAlignLeft = pTextDrawTransmit->byteLeft;
    m_TextDrawData.byteAlignRight = pTextDrawTransmit->byteRight;
    m_TextDrawData.dwStyle = pTextDrawTransmit->byteStyle;

    m_TextDrawData.fX = pTextDrawTransmit->fX;
    m_TextDrawData.fY = pTextDrawTransmit->fY;

    m_TextDrawData.dwParam1 = 0xFFFFFFFF;
    m_TextDrawData.dwParam2 = 0xFFFFFFFF;
    m_TextDrawData.byteSelectable = pTextDrawTransmit->byteSelectable;
    m_TextDrawData.wModelID = pTextDrawTransmit->wModelID;
    m_TextDrawData.vecRot.x = pTextDrawTransmit->vecRot.x;
    m_TextDrawData.vecRot.y = pTextDrawTransmit->vecRot.y;
    m_TextDrawData.vecRot.z = pTextDrawTransmit->vecRot.z;
    m_TextDrawData.fZoom = pTextDrawTransmit->fZoom;
    m_TextDrawData.wColor1 = pTextDrawTransmit->wColor1;
    m_TextDrawData.wColor2 = pTextDrawTransmit->wColor2;
    m_TextDrawData.bHasKeyCode = false;
    m_TextDrawData.iTextureSlot = -1;
    SetText(szText);

    m_TextDrawData.bHasRectArea = false;
    m_rectArea.left = 0.0f;
    m_rectArea.right = 0.0f;
    m_rectArea.top = 0.0f;
    m_rectArea.bottom = 0.0f;
    m_bHovered = false;
    m_dwHoverColor = 0;

}
// 0.3.7
CTextDraw::~CTextDraw()
{
    if (m_TextDrawData.iTextureSlot >= 0 && m_TextDrawData.iTextureSlot < 200)
    {
        DestroyTextDrawTexture(m_TextDrawData.iTextureSlot);
    }
    m_TextDrawData.iTextureSlot = -1;
}

uintptr_t LoadFromTxdSlot(const char* szSlot, const char* szTexture)
{
    RwTexture* tex = nullptr;

    // SA-MP 0.3.DL custom TextDraw sprites: "mdl-<modelId>:<textureName>"
    if (szSlot && strncasecmp(szSlot, "mdl-", 4) == 0)
    {
        tex = CCustomModels::FindCustomTexture(0, szSlot, szTexture);
        if (tex)
        {
            FLog("0.3.DL: sprite %s loaded from %s", szTexture, szSlot);
            return (uintptr_t)tex;
        }
    }

    static char *texdb[9] = { "samp", "mobile", "txd", "menu", "gta3", "gta_int", "player", "playerhi", "cutscene" };
    bool FindedLibrary = false;
    for (int i = 0; i < 9; i++)
    {
        if (!strcmp(texdb[i], szSlot))
        {
            FindedLibrary = true;
            break;
        }
    }

    if (FindedLibrary == false)
    {
        if(!tex) tex = (RwTexture*)LoadTexture(szTexture);
    }

    if(!tex) tex = (RwTexture*)LoadTexture(std::string(std::string(szTexture) + "_" + szSlot).c_str());
    if(!tex) tex = (RwTexture*)LoadTexture(std::string(std::string(szSlot) + "_" + szTexture).c_str());
    if(!tex) tex = (RwTexture*)LoadTexture(szTexture);
    if(!tex)
    {
        std::string str = szTexture;
        std::transform(str.begin(), str.end(), str.begin(), ::tolower);
        tex = (RwTexture*)LoadTexture(str.c_str());
    }
    if(!tex)
    {
        std::string str = szTexture;
        std::transform(str.begin(), str.end(), str.begin(), ::toupper);
        tex = (RwTexture*)LoadTexture(std::string(str + "_" + szSlot).c_str());
    }

    if(!tex)
    {
        tex = (RwTexture*)CUtil::LoadTextureFromDB(szSlot, szTexture);
    }

    if(!tex)
    {
        tex = CCustomModels::FindCustomTexture(0, szSlot, szTexture);
    }

    return (uintptr_t)tex;
}

void CTextDraw::Draw()
{
    if (m_TextDrawData.iTextureSlot != -1) {
        return DrawTextured();
    }

    if (m_TextDrawData.dwStyle == 4) {
        return DrawTextured();
    }

    return DrawDefault();
}

void CTextDraw::DrawDefault()
{
    if (!m_szText || !strlen(m_szText)) return;

    //CFont::AsciiToGxtChar(m_szText, m_gxtString);
    int iScreenWidth = RsGlobal->maximumWidth;
    int iScreenHeight = RsGlobal->maximumHeight;
    float fHorizHudScale = 1.0f / 640.0f;
    float fVertHudScale = 1.0f / 448.0f;

    float fScaleY = (float)iScreenHeight * fVertHudScale * m_TextDrawData.fLetterHeight * 0.5f;
    float fScaleX = (float)iScreenWidth * fHorizHudScale * m_TextDrawData.fLetterWidth;

    CFont::SetScale(fScaleX, fScaleY);

    if (m_bHovered)
    {
        uint32_t dwReversed = __builtin_bswap32(m_dwHoverColor | (0x000000FF));
        CFont::SetColor(&dwReversed);
    }
    else
    {
        CFont::SetColor(&m_TextDrawData.dwLetterColor);
    }

    CFont::SetJustify(0);

    if (m_TextDrawData.byteAlignRight) CFont::SetOrientation(2);
    else if (m_TextDrawData.byteCentered) CFont::SetOrientation(0);
    else CFont::SetOrientation(1);

    float fLineWidth = iScreenWidth * m_TextDrawData.fLineWidth * fHorizHudScale;
    CFont::SetWrapX(fLineWidth);

    float fLineHeight = iScreenWidth * m_TextDrawData.fLineHeight * fHorizHudScale;
    CFont::SetCentreSize(fLineHeight);

    CFont::SetBackground(m_TextDrawData.byteBox, 0);
    CFont::SetBackgroundColor(&m_TextDrawData.dwBoxColor);
    CFont::SetProportional(m_TextDrawData.byteProportional);
    CFont::SetDropColor(&m_TextDrawData.dwBackgroundColor);

    if (m_TextDrawData.byteOutline) {
        CFont::SetEdge(m_TextDrawData.byteOutline);
    }
    else {
        //CFont::SetEdge(m_TextDrawData.byteShadow);
        CFont::SetDropShadowPosition(m_TextDrawData.byteShadow);
    }

    CFont::SetFontStyle(m_TextDrawData.dwStyle);

    if (m_TextDrawData.bHasKeyCode) {
        //  CMessages_InsertPlayerControlKeysInString(m_szString);
    }

    float fUseY = iScreenHeight - ((448.0 - m_TextDrawData.fY) * (iScreenHeight * fVertHudScale));
    float fUseX = iScreenWidth - ((640.0 - m_TextDrawData.fX) * (iScreenWidth * fHorizHudScale));
    CFont::PrintString(fUseX, fUseY, (const char*)m_szText);

    CFont::SetEdge(0);

    if (m_TextDrawData.byteAlignRight)
    {
        m_rectArea.left = fUseX - (fLineWidth - fUseX);
        m_rectArea.right = fUseX;
        m_rectArea.bottom = fUseY;
        m_rectArea.top = fUseY + fLineHeight;
    }
    else if (m_TextDrawData.byteCentered)
    {
        m_rectArea.left = fUseX - (fLineHeight * 0.5f);
        m_rectArea.right = m_rectArea.left + fLineHeight;
        m_rectArea.bottom = fUseY;
        m_rectArea.top = fUseY + fLineWidth;
    }
    else
    {
        m_rectArea.left = fUseX;
        m_rectArea.right = fLineWidth - fUseX + fUseX;
        m_rectArea.bottom = fUseY;
        m_rectArea.top = fUseY + fLineHeight;
    }
    m_TextDrawData.bHasRectArea = true;
}

void CTextDraw::DrawTextured()
{
    float scaleX = (float)(RsGlobal->maximumWidth) * (1.0f / 640.0f);
    float scaleY = (float)(RsGlobal->maximumHeight) * (1.0f / 448.0f);

    m_rectArea.left = m_TextDrawData.fX * scaleX;
    m_rectArea.bottom = m_TextDrawData.fY * scaleY;
    m_rectArea.right = (m_TextDrawData.fX + m_TextDrawData.fLineWidth) * scaleX;
    m_rectArea.top = (m_TextDrawData.fY + m_TextDrawData.fLineHeight) * scaleY;
    m_TextDrawData.bHasRectArea = true;

    static float uv_reflected[8] = {
            0.0f, 1.0f,
            1.0f, 1.0f,
            0.0f, 0.0f,
            1.0f, 0.0f };

    static float uv_normal[8] = {
            0.0f, 0.0f,
            1.0f, 0.0f,
            0.0f, 1.0f,
            1.0f, 1.0f };

    if (m_TextDrawData.iTextureSlot < 0 || m_TextDrawData.iTextureSlot >= 200) {
        return;
    }

    uintptr_t texPtr = TextDrawTexture[m_TextDrawData.iTextureSlot];
    if (texPtr == 0) {
        return;
    }

    if (m_bHovered) {
        DrawTextureUV(texPtr, &m_rectArea, m_dwHoverColor,
                      m_TextDrawData.dwStyle == 5 ? uv_reflected : uv_normal);
    }
    else {
        DrawTextureUV(texPtr, &m_rectArea, m_TextDrawData.dwLetterColor,
                      m_TextDrawData.dwStyle == 5 ? uv_reflected : uv_normal);
    }
}

void CTextDraw::SetText(const char* szText)
{
    memset(m_szText, 0, sizeof(m_szText));
    if (szText) {
        strncpy(m_szText, szText, 800);
        m_szText[800] = 0;
    }

    if (m_TextDrawData.dwStyle == 4)
    {
        if (m_TextDrawData.iTextureSlot >= 0 && m_TextDrawData.iTextureSlot < 200)
        {
            DestroyTextDrawTexture(m_TextDrawData.iTextureSlot);
            m_TextDrawData.iTextureSlot = -1;
        }
        m_TextDrawData.iTextureSlot = GetFreeTextDrawTextureSlot();
        LoadTexture();
    }
}

void CTextDraw::LoadTexture()
{
    char txdname[64 + 1];
    memset(txdname, 0, sizeof(txdname));
    char texturename[64 + 1];
    memset(texturename, 0, sizeof(texturename));

    char* szTexture = strchr(m_szText, ':');
    if (szTexture == nullptr) return;

    size_t totalLen = strlen(m_szText);
    if (totalLen < 128 && strchr(m_szText, '\\') == nullptr && strchr(m_szText, '/') == nullptr)
    {
        size_t txdLen = static_cast<size_t>(szTexture - m_szText);
        if (txdLen > 64) txdLen = 64;
        strncpy(txdname, m_szText, txdLen);
        txdname[txdLen] = '\0';

        strncpy(texturename, szTexture + 1, 64);
        texturename[64] = '\0';

        if (m_TextDrawData.iTextureSlot >= 0 && m_TextDrawData.iTextureSlot < 200)
            TextDrawTexture[m_TextDrawData.iTextureSlot] = ::LoadFromTxdSlot(txdname, texturename);
    }
}

void CTextDraw::RefreshCustomModel(int32_t serverModelId)
{
    if (m_TextDrawData.dwStyle == 4)
    {
        if (strncasecmp(m_szText, "mdl-", 4) == 0 && strchr(m_szText, ':') != nullptr)
        {
            const char* numStr = m_szText + 4;
            if (*numStr == '-') ++numStr;
            char* endPtr = nullptr;
            long parsed = strtol(numStr, &endPtr, 10);
            if (endPtr != numStr && parsed > 0 && parsed <= 30000 &&
                (serverModelId == -static_cast<int32_t>(parsed) || serverModelId == static_cast<int32_t>(parsed)))
            {
                if (m_TextDrawData.iTextureSlot >= 0 && m_TextDrawData.iTextureSlot < 200)
                {
                    DestroyTextDrawTexture(m_TextDrawData.iTextureSlot);
                    m_TextDrawData.iTextureSlot = -1;
                }
                m_TextDrawData.iTextureSlot = GetFreeTextDrawTextureSlot();
                LoadTexture();
            }
        }
        return;
    }

    if (m_TextDrawData.dwStyle == 5)
    {
        uint16_t rawId = m_TextDrawData.wModelID;
        int32_t tdServerId = static_cast<int32_t>(rawId);
        if (rawId < static_cast<uint16_t>(CCustomModels::MIN_CUSTOM_SKIN_ID) ||
            rawId > static_cast<uint16_t>(CCustomModels::MAX_CUSTOM_SKIN_ID))
        {
            int16_t signedId = static_cast<int16_t>(rawId);
            if (signedId < 0) tdServerId = static_cast<int32_t>(signedId);
        }

        if (tdServerId == serverModelId)
        {
            if (m_TextDrawData.iTextureSlot >= 0 && m_TextDrawData.iTextureSlot < 200)
            {
                DestroyTextDrawTexture(m_TextDrawData.iTextureSlot);
            }
            m_TextDrawData.iTextureSlot = -1;
        }
    }
}

void CTextDraw::SnapshotProcess()
{
    if (m_TextDrawData.dwStyle != 5 || m_TextDrawData.iTextureSlot != -1) {
        return;
    }

    uintptr_t snapshot = 0;
    CVector offset = {0.0f, 0.0f, 0.0f};
    int32_t resolvedModel = CCustomModels::ResolveTextDrawModelId(m_TextDrawData.wModelID);
    // PED MODEL
    if (resolvedModel >= 0 && IsValidPedModel(static_cast<uint>(resolvedModel)))
    {
        /*if (!IsExistinfoForModel(m_TextDrawData.wModelID))
            m_TextDrawData.wModelID = 0;*/

        snapshot = (uintptr_t)pSnapShotHelper->CreatePedSnapShot(
                resolvedModel,
                m_TextDrawData.dwBackgroundColor,
                &m_TextDrawData.vecRot,
                m_TextDrawData.fZoom);
    }
        // VEHICLE MODEL
    else if (resolvedModel >= 400 && resolvedModel <= 611 || resolvedModel >= 12500 && resolvedModel <= 12799)
    {
        snapshot = (uintptr_t)pSnapShotHelper->CreateVehicleSnapShot(
                resolvedModel,
                m_TextDrawData.dwBackgroundColor,
                &m_TextDrawData.vecRot,
                m_TextDrawData.fZoom,
                m_TextDrawData.wColor1,
                m_TextDrawData.wColor2
        );
    }
        // OBJECT MODEL

    else
    {
        if (resolvedModel < 0 || resolvedModel >= TOTAL_DFF_MODEL_IDS || !CModelInfo::GetModelInfo(resolvedModel))
            resolvedModel = 18631;
        snapshot = (uintptr_t)pSnapShotHelper->CreateObjectSnapShot(
                resolvedModel,
                m_TextDrawData.dwBackgroundColor,
                &m_TextDrawData.vecRot,
                m_TextDrawData.fZoom
        );
    }

    if (snapshot)
    {
        int slot = GetFreeTextDrawTextureSlot();
        if (slot >= 0 && slot < 200)
        {
            m_TextDrawData.iTextureSlot = slot;
            TextDrawTexture[slot] = snapshot;
        }
        else
        {
            RwTextureDestroy(reinterpret_cast<RwTexture*>(snapshot));
        }
    }
}
