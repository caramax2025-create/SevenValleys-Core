/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Seven Valleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "transfer/NativeDropTarget.h"

#include <QHash>

#include <utility>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <objidl.h>
#include <oleidl.h>
#include <shellapi.h>
#include <windows.h>

namespace deskflow::gui {

namespace {

QStringList filesFromDataObject(IDataObject *obj)
{
  QStringList out;
  if (obj == nullptr)
    return out;

  FORMATETC fe = {};
  fe.cfFormat = CF_HDROP;
  fe.dwAspect = DVASPECT_CONTENT;
  fe.lindex = -1;
  fe.tymed = TYMED_HGLOBAL;

  STGMEDIUM sm = {};
  if (FAILED(obj->GetData(&fe, &sm)))
    return out;

  HDROP drop = static_cast<HDROP>(GlobalLock(sm.hGlobal));
  if (drop != nullptr) {
    const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
      wchar_t buf[MAX_PATH * 2] = {};
      const UINT len = DragQueryFileW(drop, i, buf, MAX_PATH * 2 - 1);
      if (len > 0)
        out << QString::fromWCharArray(buf, int(len));
    }
    GlobalUnlock(sm.hGlobal);
  }
  ReleaseStgMedium(&sm);
  return out;
}

class DropTarget final : public IDropTarget
{
public:
  DropTarget(NativeDropHandler enterCb, NativeDropHandler dropCb, std::function<void()> leaveCb)
      : m_enter(std::move(enterCb)), m_drop(std::move(dropCb)), m_leave(std::move(leaveCb))
  {
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override
  {
    if (ppv == nullptr)
      return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDropTarget)) {
      *ppv = static_cast<IDropTarget *>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }

  ULONG STDMETHODCALLTYPE AddRef() override
  {
    return ULONG(InterlockedIncrement(&m_ref));
  }

  ULONG STDMETHODCALLTYPE Release() override
  {
    const LONG now = InterlockedDecrement(&m_ref);
    if (now == 0) {
      delete this;
      return 0;
    }
    return ULONG(now);
  }

  HRESULT STDMETHODCALLTYPE DragEnter(IDataObject *data, DWORD, POINTL pt, DWORD *effect) override
  {
    m_paths = filesFromDataObject(data);
    m_hasFiles = !m_paths.isEmpty();
    if (effect != nullptr)
      *effect = m_hasFiles ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    if (m_hasFiles && m_enter)
      m_enter(m_paths, QPoint(int(pt.x), int(pt.y)));
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL pt, DWORD *effect) override
  {
    if (effect != nullptr)
      *effect = m_hasFiles ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    if (m_hasFiles && m_enter)
      m_enter(m_paths, QPoint(int(pt.x), int(pt.y)));
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE DragLeave() override
  {
    m_hasFiles = false;
    m_paths.clear();
    if (m_leave)
      m_leave();
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE Drop(IDataObject *data, DWORD, POINTL pt, DWORD *effect) override
  {
    QStringList paths = filesFromDataObject(data);
    if (paths.isEmpty())
      paths = m_paths;
    if (effect != nullptr)
      *effect = DROPEFFECT_COPY;
    m_hasFiles = false;
    m_paths.clear();
    if (!paths.isEmpty() && m_drop)
      m_drop(paths, QPoint(int(pt.x), int(pt.y)));
    return S_OK;
  }

private:
  LONG m_ref = 1;
  NativeDropHandler m_enter;
  NativeDropHandler m_drop;
  std::function<void()> m_leave;
  QStringList m_paths;
  bool m_hasFiles = false;
};

QHash<void *, DropTarget *> g_targets;

} // namespace

long installNativeDropTarget(void *hwnd, NativeDropHandler onEnter, NativeDropHandler onDrop, std::function<void()> onLeave)
{
  if (hwnd == nullptr)
    return E_INVALIDARG;

  const HRESULT hrInit = OleInitialize(nullptr);
  removeNativeDropTarget(hwnd);

  auto *target = new DropTarget(std::move(onEnter), std::move(onDrop), std::move(onLeave));
  const HRESULT hr = RegisterDragDrop(static_cast<HWND>(hwnd), target);
  if (FAILED(hr)) {
    target->Release();
    // 把初始化结果的高位也带回去，方便判断是不是线程模型问题
    return long(hr) | (long(hrInit) & 0x0000FFFF00000000LL);
  }
  g_targets.insert(hwnd, target);
  return S_OK;
}

void removeNativeDropTarget(void *hwnd)
{
  if (hwnd == nullptr)
    return;
  auto it = g_targets.find(hwnd);
  if (it == g_targets.end())
    return;
  RevokeDragDrop(static_cast<HWND>(hwnd));
  it.value()->Release();
  g_targets.erase(it);
}

} // namespace deskflow::gui
