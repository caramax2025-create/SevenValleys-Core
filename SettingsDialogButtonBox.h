/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QString>
#include <QWidget>

class QLabel;
class QDialogButtonBox;

class SettingsDialogButtonBox : public QWidget
{
  Q_OBJECT
public:
  explicit SettingsDialogButtonBox(QWidget *parent = nullptr);
  void enableSave(bool enable);
  void enableReset(bool enable);
  void enableRestoreDefaults(bool enable);
Q_SIGNALS:
  void accepted();
  void rejected();
  void reset();
  void restoreDefault();

protected:
  void changeEvent(QEvent *e) override;

private:
  void updateText();
  void settingsWritableChanged(bool writable);
  void setButtonHint(int which, bool enable, const QString &enabledHint, const QString &disabledHint);
  QDialogButtonBox *m_buttonBox = nullptr;
  QLabel *m_lblText = nullptr;
  QLabel *m_lblIcon = nullptr;
};
