/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Seven Valleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "transfer/DropDestination.h"

#include <QDir>

#ifndef NOMINMAX
#define NOMINMAX
#endif

// 这里不能开 WIN32_LEAN_AND_MEAN：exdisp.h 依赖 windows.h 带进来的 MIDL_INTERFACE / OLE 基础类型
#include <windows.h>

#include <objbase.h>
#include <objidl.h>
#include <ole2.h>
#include <oleauto.h>
#include <ocidl.h>
#include <exdisp.h>
#include <shlguid.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>

#include <vector>

namespace deskflow::gui {

namespace {

QString fromWide(const wchar_t *text)
{
  return text == nullptr ? QString() : QString::fromWCharArray(text);
}

struct ComScope
{
  bool ready = false;
  bool owner = false;
  ComScope()
  {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    owner = SUCCEEDED(hr);
    ready = owner || hr == RPC_E_CHANGED_MODE;
  }
  ~ComScope()
  {
    if (owner)
      CoUninitialize();
  }
};

QString windowClass(HWND hwnd)
{
  wchar_t cls[64] = {};
  if (hwnd != nullptr)
    GetClassNameW(hwnd, cls, 64);
  return QString::fromWCharArray(cls);
}

bool isDesktopClass(const QString &cls)
{
  return cls == QStringLiteral("Progman") || cls == QStringLiteral("WorkerW") ||
         cls == QStringLiteral("Shell_TrayWnd") || cls == QStringLiteral("Shell_SecondaryTrayWnd");
}

QString folderFromBrowser(IWebBrowser2 *browser)
{
  QString path;
  IServiceProvider *provider = nullptr;
  if (FAILED(browser->QueryInterface(IID_IServiceProvider, reinterpret_cast<void **>(&provider))) || provider == nullptr)
    return path;

  IShellBrowser *shellBrowser = nullptr;
  if (SUCCEEDED(provider->QueryService(SID_STopLevelBrowser, IID_IShellBrowser, reinterpret_cast<void **>(&shellBrowser))) &&
      shellBrowser != nullptr) {
    IShellView *view = nullptr;
    if (SUCCEEDED(shellBrowser->QueryActiveShellView(&view)) && view != nullptr) {
      IFolderView *folderView = nullptr;
      if (SUCCEEDED(view->QueryInterface(IID_IFolderView, reinterpret_cast<void **>(&folderView))) && folderView != nullptr) {
        IPersistFolder2 *persist = nullptr;
        if (SUCCEEDED(folderView->GetFolder(IID_IPersistFolder2, reinterpret_cast<void **>(&persist))) && persist != nullptr) {
          PIDLIST_ABSOLUTE pidl = nullptr;
          if (SUCCEEDED(persist->GetCurFolder(&pidl)) && pidl != nullptr) {
            wchar_t buffer[MAX_PATH * 2] = {};
            if (SHGetPathFromIDListW(pidl, buffer))
              path = fromWide(buffer);
            CoTaskMemFree(pidl);
          }
          persist->Release();
        }
        folderView->Release();
      }
      view->Release();
    }
    shellBrowser->Release();
  }
  provider->Release();
  return path;
}

/** 找到 path 对应的那个资源管理器视图（桌面也算） */
IFolderView2 *folderViewForPath(const QString &path, IShellView **viewOut)
{
  *viewOut = nullptr;
  IShellWindows *shellWindows = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_IShellWindows, reinterpret_cast<void **>(&shellWindows))) ||
      shellWindows == nullptr)
    return nullptr;

  IFolderView2 *result = nullptr;
  long count = 0;
  shellWindows->get_Count(&count);
  for (long i = 0; i < count && result == nullptr; ++i) {
    VARIANT index;
    VariantInit(&index);
    index.vt = VT_I4;
    index.lVal = i;

    IDispatch *dispatch = nullptr;
    if (FAILED(shellWindows->Item(index, &dispatch)) || dispatch == nullptr)
      continue;

    IWebBrowser2 *browser = nullptr;
    if (SUCCEEDED(dispatch->QueryInterface(IID_IWebBrowser2, reinterpret_cast<void **>(&browser))) && browser != nullptr) {
      const QString candidate = folderFromBrowser(browser);
      if (!candidate.isEmpty() && QDir::toNativeSeparators(candidate).compare(QDir::toNativeSeparators(path), Qt::CaseInsensitive) == 0) {
        IServiceProvider *provider = nullptr;
        if (SUCCEEDED(browser->QueryInterface(IID_IServiceProvider, reinterpret_cast<void **>(&provider))) && provider != nullptr) {
          IShellBrowser *shellBrowser = nullptr;
          if (SUCCEEDED(provider->QueryService(SID_STopLevelBrowser, IID_IShellBrowser, reinterpret_cast<void **>(&shellBrowser))) &&
              shellBrowser != nullptr) {
            IShellView *view = nullptr;
            if (SUCCEEDED(shellBrowser->QueryActiveShellView(&view)) && view != nullptr) {
              if (SUCCEEDED(view->QueryInterface(IID_IFolderView2, reinterpret_cast<void **>(&result)) ) && result != nullptr)
                *viewOut = view;
              else
                view->Release();
            }
            shellBrowser->Release();
          }
          provider->Release();
        }
      }
      browser->Release();
    }
    dispatch->Release();
  }
  shellWindows->Release();
  return result;
}

QString desktopPidlPath(IShellFolder *folder, HWND owner, const QString &name, PIDLIST_RELATIVE *out)
{
  wchar_t wide[MAX_PATH * 2] = {};
  const int len = int(name.toWCharArray(wide));
  wide[len] = 0;
  PIDLIST_RELATIVE pidl = nullptr;
  if (FAILED(folder->ParseDisplayName(owner, nullptr, wide, nullptr, &pidl, nullptr)))
    return QString();
  *out = pidl;
  return name;
}

/** 桌面（Progman / WorkerW）不在 ShellWindows 的索引序列里，得按 SWC_DESKTOP 单独取 */
IShellView *desktopShellView()
{
  IShellWindows *shellWindows = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_IShellWindows, reinterpret_cast<void **>(&shellWindows))) ||
      shellWindows == nullptr)
    return nullptr;

  VARIANT index;
  VariantInit(&index);
  index.vt = VT_I4;
  index.lVal = SWC_DESKTOP;

  IShellView *found = nullptr;
  IDispatch *dispatch = nullptr;
  if (SUCCEEDED(shellWindows->Item(index, &dispatch)) && dispatch != nullptr) {
    IServiceProvider *provider = nullptr;
    if (SUCCEEDED(dispatch->QueryInterface(IID_IServiceProvider, reinterpret_cast<void **>(&provider))) && provider != nullptr) {
      IShellBrowser *shellBrowser = nullptr;
      if (SUCCEEDED(provider->QueryService(SID_STopLevelBrowser, IID_IShellBrowser, reinterpret_cast<void **>(&shellBrowser))) &&
          shellBrowser != nullptr) {
        IShellView *view = nullptr;
        if (SUCCEEDED(shellBrowser->QueryActiveShellView(&view)) && view != nullptr)
          found = view;
        shellBrowser->Release();
      }
      provider->Release();
    }
    dispatch->Release();
  }
  shellWindows->Release();
  return found;
}

/** 按窗口句柄找到对应的资源管理器 shell 视图（桌面也算） */
IShellView *shellViewForRoot(HWND root)
{
  if (root == nullptr)
    return nullptr;

  const bool desktop = isDesktopClass(windowClass(root));

  // 桌面走专门的分支：按索引遍历 ShellWindows 是取不到桌面那一项的，
  // 而拖桌面图标恰恰是最常见的用法——取不到就等于“这次拖拽失灵”。
  if (desktop) {
    if (IShellView *desktopView = desktopShellView())
      return desktopView;
  }

  IShellWindows *shellWindows = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_IShellWindows, reinterpret_cast<void **>(&shellWindows))) ||
      shellWindows == nullptr)
    return nullptr;

  IShellView *found = nullptr;
  long count = 0;
  shellWindows->get_Count(&count);
  for (long i = 0; i < count && found == nullptr; ++i) {
    VARIANT index;
    VariantInit(&index);
    index.vt = VT_I4;
    index.lVal = i;

    IDispatch *dispatch = nullptr;
    if (FAILED(shellWindows->Item(index, &dispatch)) || dispatch == nullptr)
      continue;

    IWebBrowser2 *browser = nullptr;
    if (SUCCEEDED(dispatch->QueryInterface(IID_IWebBrowser2, reinterpret_cast<void **>(&browser))) && browser != nullptr) {
      SHANDLE_PTR hwnd = 0;
      browser->get_HWND(&hwnd);
      HWND wh = reinterpret_cast<HWND>(hwnd);

      bool match = wh == root;
      if (!match && desktop && wh != nullptr)
        match = isDesktopClass(windowClass(GetAncestor(wh, GA_ROOT)));

      if (match) {
        IServiceProvider *provider = nullptr;
        if (SUCCEEDED(browser->QueryInterface(IID_IServiceProvider, reinterpret_cast<void **>(&provider))) && provider != nullptr) {
          IShellBrowser *shellBrowser = nullptr;
          if (SUCCEEDED(provider->QueryService(SID_STopLevelBrowser, IID_IShellBrowser, reinterpret_cast<void **>(&shellBrowser))) &&
              shellBrowser != nullptr) {
            IShellView *view = nullptr;
            if (SUCCEEDED(shellBrowser->QueryActiveShellView(&view)) && view != nullptr)
              found = view;
            shellBrowser->Release();
          }
          provider->Release();
        }
      }
      browser->Release();
    }
    dispatch->Release();
  }
  shellWindows->Release();
  return found;
}

HWND rootUnderPoint(POINT pt)
{
  HWND hit = WindowFromPoint(pt);
  return hit != nullptr ? GetAncestor(hit, GA_ROOT) : nullptr;
}

} // namespace

QString desktopFolderPath()
{
  PWSTR wide = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &wide)) && wide != nullptr) {
    const QString path = fromWide(wide);
    CoTaskMemFree(wide);
    return QDir::toNativeSeparators(path);
  }
  return QDir::toNativeSeparators(QDir(QDir::homePath()).absoluteFilePath(QStringLiteral("Desktop")));
}

QString folderPathUnderCursor()
{
  ComScope com;
  POINT pt = {};
  GetCursorPos(&pt);

  HWND hit = WindowFromPoint(pt);
  HWND root = hit != nullptr ? GetAncestor(hit, GA_ROOT) : nullptr;

  if (isDesktopClass(windowClass(root)))
    return desktopFolderPath();

  IShellWindows *shellWindows = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_IShellWindows, reinterpret_cast<void **>(&shellWindows))) ||
      shellWindows == nullptr)
    return desktopFolderPath();

  QString found;
  long count = 0;
  shellWindows->get_Count(&count);
  for (long i = 0; i < count && found.isEmpty(); ++i) {
    VARIANT index;
    VariantInit(&index);
    index.vt = VT_I4;
    index.lVal = i;

    IDispatch *dispatch = nullptr;
    if (FAILED(shellWindows->Item(index, &dispatch)) || dispatch == nullptr)
      continue;

    IWebBrowser2 *browser = nullptr;
    if (SUCCEEDED(dispatch->QueryInterface(IID_IWebBrowser2, reinterpret_cast<void **>(&browser))) && browser != nullptr) {
      SHANDLE_PTR hwnd = 0;
      browser->get_HWND(&hwnd);
      if (root != nullptr && reinterpret_cast<HWND>(hwnd) == root)
        found = folderFromBrowser(browser);
      browser->Release();
    }
    dispatch->Release();
  }
  shellWindows->Release();

  if (found.isEmpty())
    return desktopFolderPath();
  if (!QDir(found).exists())
    return desktopFolderPath();
  return QDir::toNativeSeparators(found);
}

bool placeItemsAtPoint(const QString &folderPath, const QStringList &fileNames, const QPoint &screenPoint)
{
  if (fileNames.isEmpty() || folderPath.isEmpty())
    return false;

  ComScope com;
  const QString normalized = QDir::toNativeSeparators(folderPath);

  IShellView *view = nullptr;
  IFolderView2 *folderView = folderViewForPath(normalized, &view);
  if (folderView == nullptr) {
    // 桌面不一定会出现在 ShellWindows 里，单独处理一次
    if (normalized.compare(desktopFolderPath(), Qt::CaseInsensitive) != 0)
      return false;
  }

  PIDLIST_ABSOLUTE folderPidl = nullptr;
  wchar_t wide[MAX_PATH * 2] = {};
  const int len = int(normalized.toWCharArray(wide));
  wide[len] = 0;
  if (FAILED(SHParseDisplayName(wide, nullptr, &folderPidl, 0, nullptr)) || folderPidl == nullptr) {
    if (folderView != nullptr)
      folderView->Release();
    if (view != nullptr)
      view->Release();
    return false;
  }

  IShellFolder *folder = nullptr;
  if (FAILED(SHBindToParent(folderPidl, IID_IShellFolder, reinterpret_cast<void **>(&folder), nullptr)) || folder == nullptr) {
    CoTaskMemFree(folderPidl);
    if (folderView != nullptr)
      folderView->Release();
    if (view != nullptr)
      view->Release();
    return false;
  }

  HWND viewHwnd = nullptr;
  if (view != nullptr)
    view->GetWindow(&viewHwnd);
  POINT point = {screenPoint.x(), screenPoint.y()};
  if (viewHwnd != nullptr)
    ScreenToClient(viewHwnd, &point);

  std::vector<PIDLIST_RELATIVE> children;
  for (const auto &name : fileNames) {
    PIDLIST_RELATIVE child = nullptr;
    if (!desktopPidlPath(folder, viewHwnd, name, &child).isEmpty())
      children.push_back(child);
  }

  bool done = false;
  if (folderView != nullptr && !children.empty()) {
    std::vector<PCUITEMID_CHILD> childPtrs;
    for (const auto &child : children)
      childPtrs.push_back(reinterpret_cast<PCUITEMID_CHILD>(child));
    std::vector<POINT> points(childPtrs.size(), point);
    const HRESULT hr =
        folderView->SelectAndPositionItems(UINT(childPtrs.size()), childPtrs.data(), points.data(), SVSI_POSITIONITEM);
    done = SUCCEEDED(hr);
  }

  for (auto *child : children)
    CoTaskMemFree(child);
  folder->Release();
  CoTaskMemFree(folderPidl);
  if (folderView != nullptr)
    folderView->Release();
  if (view != nullptr)
    view->Release();
  return done;
}

QStringList selectedPathsAtPoint(const QPoint &screenPoint)
{
  QStringList paths;

  ComScope com;
  POINT pt = {screenPoint.x(), screenPoint.y()};
  IShellView *view = shellViewForRoot(rootUnderPoint(pt));
  if (view == nullptr)
    return paths;

  IFolderView *folderView = nullptr;
  if (SUCCEEDED(view->QueryInterface(IID_IFolderView, reinterpret_cast<void **>(&folderView))) && folderView != nullptr) {
    IShellItemArray *items = nullptr;
    if (SUCCEEDED(folderView->Items(SVGIO_SELECTION, IID_IShellItemArray, reinterpret_cast<void **>(&items))) &&
        items != nullptr) {
      DWORD count = 0;
      if (SUCCEEDED(items->GetCount(&count))) {
        for (DWORD i = 0; i < count; ++i) {
          IShellItem *item = nullptr;
          if (FAILED(items->GetItemAt(i, &item)) || item == nullptr)
            continue;
          PWSTR wide = nullptr;
          if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &wide)) && wide != nullptr) {
            paths << QDir::toNativeSeparators(fromWide(wide));
            CoTaskMemFree(wide);
          }
          item->Release();
        }
      }
      items->Release();
    }
    folderView->Release();
  }
  view->Release();
  return paths;
}

bool pressedOnSelectedItem(const QPoint &screenPoint)
{
  ComScope com;
  POINT pt = {screenPoint.x(), screenPoint.y()};
  IShellView *view = shellViewForRoot(rootUnderPoint(pt));
  if (view == nullptr)
    return false;

  bool hit = false;
  IFolderView2 *folderView = nullptr;
  if (SUCCEEDED(view->QueryInterface(IID_IFolderView2, reinterpret_cast<void **>(&folderView))) && folderView != nullptr) {
    HWND viewHwnd = nullptr;
    view->GetWindow(&viewHwnd);
    POINT client = pt;
    if (viewHwnd != nullptr)
      ScreenToClient(viewHwnd, &client);

    POINT spacing = {48, 48};
    folderView->GetSpacing(&spacing);

    int count = 0;
    folderView->ItemCount(SVGIO_SELECTION, &count);
    for (int i = 0; i < count && !hit; ++i) {
      PITEMID_CHILD pidl = nullptr;
      if (SUCCEEDED(folderView->Item(i, &pidl)) && pidl != nullptr) {
        POINT pos = {};
        if (SUCCEEDED(folderView->GetItemPosition(pidl, &pos))) {
          if (client.x >= pos.x && client.x <= pos.x + spacing.x && client.y >= pos.y && client.y <= pos.y + spacing.y)
            hit = true;
        }
        CoTaskMemFree(pidl);
      }
    }
    folderView->Release();
  }
  view->Release();
  return hit;
}

} // namespace deskflow::gui
