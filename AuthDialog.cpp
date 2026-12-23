/*
 * SevenValleys - 七谷智能跨屏系统
 * V3.55 账号体系：登录 / 注册对话框（接云端校验，深色星空风格）
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "AuthDialog.h"

#include <QCheckBox>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPolygonF>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace {
// 深色星空主题：与主界面「机群视图」配色一致
const auto kAccent = QStringLiteral("#4FC3F7");        // 青蓝强调
const auto kAccentDark = QStringLiteral("#3AA6D8");
const auto kTextMain = QStringLiteral("#EAF2FB");      // 主文字
const auto kTextSub = QStringLiteral("#8FA6C4");       // 次文字
const auto kErr = QStringLiteral("#FF6B7A");
const auto kBgDeep = QStringLiteral("#0B1220");        // 深空底

// 主界面走全局 QT_SCALE_FACTOR=0.8；登录框是独立弹窗，需要反向放大 1/0.8=1.25，
// 才能让它的物理尺寸、字号、边距保持原来的 400×436，不受主界面缩放影响。
constexpr qreal kAuthCompensate = 1.25;
inline int ac(int v) { return qRound(v * kAuthCompensate); }
inline qreal acr(qreal v) { return v * kAuthCompensate; }

// 把样式表里所有 px 数值按补偿系数放大；全局 0.8 缩放后物理值回到原样。
QString scaleAuthStyle(const QString &style)
{
  static const QRegularExpression re(QStringLiteral("(\\d+(?:\\.\\d+)?)px"));
  QString out;
  int last = 0;
  auto it = re.globalMatch(style);
  while (it.hasNext()) {
    const auto m = it.next();
    out += style.mid(last, m.capturedStart() - last);
    out += QString::number(ac(m.captured(1).toInt())) + QStringLiteral("px");
    last = m.capturedEnd();
  }
  out += style.mid(last);
  return out;
}

// 递归补偿布局的边距与间距（只对布局本身，不重复处理控件）。
void scaleAuthLayout(QLayout *l)
{
  if (!l)
    return;
  int lm, lt, lr, lb;
  l->getContentsMargins(&lm, &lt, &lr, &lb);
  l->setContentsMargins(ac(lm), ac(lt), ac(lr), ac(lb));
  l->setSpacing(ac(l->spacing()));
  for (int i = 0; i < l->count(); ++i)
    if (QLayout *sub = l->itemAt(i)->layout())
      scaleAuthLayout(sub);
}

// 递归补偿控件的字体、固定尺寸与样式表；
// 只在 buildUi() 末尾调用一次，避免重复放大。
void scaleAuthWidget(QWidget *w)
{
  if (!w)
    return;

  QFont f = w->font();
  if (f.pointSizeF() > 0)
    f.setPointSizeF(f.pointSizeF() * kAuthCompensate);
  else if (f.pixelSize() > 0)
    f.setPixelSize(ac(f.pixelSize()));
  w->setFont(f);

  const auto scaleDim = [](int v) { return v < 0 ? v : ac(v); };
  w->setMinimumSize(scaleDim(w->minimumWidth()), scaleDim(w->minimumHeight()));
  if (w->maximumWidth() != QWIDGETSIZE_MAX || w->maximumHeight() != QWIDGETSIZE_MAX)
    w->setMaximumSize(scaleDim(w->maximumWidth()), scaleDim(w->maximumHeight()));

  scaleAuthLayout(w->layout());

  const QString ss = w->styleSheet();
  if (!ss.isEmpty())
    w->setStyleSheet(scaleAuthStyle(ss));

  for (QWidget *c : w->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly))
    scaleAuthWidget(c);
}

// 输入框：半透明深色玻璃质感
const auto kFieldStyle = QStringLiteral(
    "QLineEdit {"
    "  border: 1px solid #2A3A54;"
    "  border-radius: 8px;"
    "  padding: 7px 11px;"
    "  font-size: 12px;"
    "  color: %1;"
    "  background: rgba(18,30,52,0.85);"
    "  selection-background-color: #2B6CB0;"
    "}"
    "QLineEdit:focus { border: 1px solid %2; background: rgba(22,38,66,0.95); }"
    "QLineEdit::placeholder { color: #637795; }"
).arg(kTextMain, kAccent);

const auto kPrimaryBtnStyle = QStringLiteral(
    "QPushButton {"
    "  background: qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 #3AA6D8, stop:1 #4FC3F7);"
    "  color: #071522;"
    "  border: none;"
    "  border-radius: 8px;"
    "  font-size: 13px;"
    "  font-weight: 700;"
    "  padding: 8px;"
    "}"
    "QPushButton:hover { background: qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 #4FC3F7, stop:1 #6FD4FA); }"
    "QPushButton:pressed { background: #2E8FBF; }"
    "QPushButton:disabled { background: #274257; color: #6D829A; }"
);

const auto kGhostBtnStyle = QStringLiteral(
    "QPushButton {"
    "  background: transparent;"
    "  color: %1;"
    "  border: 1px solid #2A3A54;"
    "  border-radius: 8px;"
    "  font-size: 12px;"
    "  padding: 6px 10px;"
    "}"
    "QPushButton:hover { color: %2; border-color: %2; }"
    "QPushButton:disabled { color: #5A6B82; border-color: #223046; }"
).arg(kAccent, QStringLiteral("#7FD8FA"));

bool validEmail(const QString &s)
{
  static const QRegularExpression re(QStringLiteral(R"(^[^\s@]+@[^\s@]+\.[^\s@]+$)"));
  return re.match(s).hasMatch();
}

// 双山峰品牌图标：与主界面左上角同款（左青绿大峰 + 右蓝色小峰，深蓝圆角底）
class MountainLogo : public QWidget
{
public:
  explicit MountainLogo(QWidget *parent = nullptr) : QWidget(parent) {}
protected:
  void paintEvent(QPaintEvent *) override
  {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    // 图案区内缩，四周留出光边空间
    const QRectF ir = QRectF(rect()).adjusted(ac(5), ac(5), -ac(5), -ac(5));
    const QPointF c = ir.center();

    // 四周青蓝光晕（径向渐变：中心半透明青蓝 → 边缘全透明）
    QRadialGradient halo(c, ir.width() * 0.78);
    halo.setColorAt(0.0, QColor(79, 195, 247, 120));
    halo.setColorAt(0.45, QColor(79, 195, 247, 55));
    halo.setColorAt(1.0, QColor(79, 195, 247, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(halo);
    p.drawEllipse(c, ir.width() * 0.78, ir.height() * 0.78);

    // 圆角深蓝底（图案区）
    const QRectF r = ir.adjusted(0.5, 0.5, -0.5, -0.5);
    QLinearGradient bg(r.topLeft(), r.bottomRight());
    bg.setColorAt(0, QColor(QStringLiteral("#1B3250")));
    bg.setColorAt(1, QColor(QStringLiteral("#0E1C30")));
    p.setPen(QPen(QColor(110, 210, 250, 170), acr(1.2)));
    p.setBrush(bg);
    p.drawRoundedRect(r, ac(7), ac(7));
    // 双峰：左大峰（青绿），右小峰（蓝）
    const qreal base = r.bottom() - r.height() * 0.24;
    const qreal peakL = r.top() + r.height() * 0.22;
    const qreal peakR = r.top() + r.height() * 0.38;
    QPolygonF left;
    left << QPointF(r.left() + r.width()*0.14, base)
         << QPointF(r.left() + r.width()*0.46, peakL)
         << QPointF(r.left() + r.width()*0.58, base);
    QPolygonF right;
    right << QPointF(r.left() + r.width()*0.44, base)
          << QPointF(r.left() + r.width()*0.68, peakR)
          << QPointF(r.left() + r.width()*0.86, base);
    QLinearGradient lg(QPointF(r.left(), peakL), QPointF(r.left(), base));
    lg.setColorAt(0, QColor(QStringLiteral("#5FE0D0")));
    lg.setColorAt(1, QColor(QStringLiteral("#2FA9A6")));
    p.setPen(Qt::NoPen);
    p.setBrush(lg);
    p.drawPolygon(left);
    QLinearGradient rg(QPointF(r.left(), peakR), QPointF(r.left(), base));
    rg.setColorAt(0, QColor(QStringLiteral("#5AB6F5")));
    rg.setColorAt(1, QColor(QStringLiteral("#2E7FC4")));
    p.setBrush(rg);
    p.drawPolygon(right);
  }
};
} // namespace

AuthDialog::AuthDialog(QWidget *parent)
    : QDialog(parent), m_client(new CloudAuthClient(this))
{
  buildUi();
  connect(m_client, &CloudAuthClient::sendCodeFinished,
          this, &AuthDialog::onSendCodeFinished);
  connect(m_client, &CloudAuthClient::authFinished,
          this, &AuthDialog::onAuthFinished);
  // 若用户此前勾选了「保存密码」，预填凭证。
  // 新行为：有保存凭证时启动 6 秒自动登录倒计时，点「取消」或改动输入即中止。
  QString savedUser, savedPass;
  if (m_client->savedCredentials(savedUser, savedPass)) {
    m_loginEmail->setText(savedUser);
    m_loginPwd->setText(savedPass);
    m_savePwd->setChecked(true);
  }
  // 用户一旦手动改动输入，视为放弃自动登录
  connect(m_loginEmail, &QLineEdit::textChanged, this,
          [this]() { stopAutoLoginCountdown(); });
  connect(m_loginPwd, &QLineEdit::textChanged, this,
          [this]() { stopAutoLoginCountdown(); });
  startAutoLoginCountdown();
}

AuthDialog::~AuthDialog() = default;

void AuthDialog::paintEvent(QPaintEvent * /*event*/)
{
  // 深空渐变 + 静态星点，风格与主界面一致
  QPainter p(this);
  QLinearGradient g(0, 0, width(), height());
  g.setColorAt(0, QColor(QStringLiteral("#0D1526")));
  g.setColorAt(0.55, QColor(QStringLiteral("#0A1120")));
  g.setColorAt(1, QColor(QStringLiteral("#101C33")));
  p.fillRect(rect(), g);

  QRandomGenerator rng(20261213u);
  for (int i = 0; i < 70; ++i) {
    const int x = static_cast<int>(rng.bounded(width()));
    const int y = static_cast<int>(rng.bounded(height()));
    const double a = 0.10 + (rng.bounded(100) / 100.0) * 0.45;
    const int rad = ac((i % 9 == 0) ? 2 : 1);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(210, 230, 255, static_cast<int>(a * 180)));
    p.drawEllipse(QPoint(x, y), rad, rad);
  }
  // 顶部青蓝辉光
  QRadialGradient glow(width() * 0.5, ac(-20), width() * 0.8);
  glow.setColorAt(0, QColor(79, 195, 247, 34));
  glow.setColorAt(1, QColor(79, 195, 247, 0));
  p.fillRect(rect(), glow);
  // 深空渐变标题栏底色（y < 36），与主界面标题栏一致
  QLinearGradient tg(0, 0, width(), 0);
  tg.setColorAt(0, QColor(QStringLiteral("#111B30")));
  tg.setColorAt(1, QColor(QStringLiteral("#0E1728")));
  p.fillRect(0, 0, width(), ac(36), tg);
  // 细边框，明确窗口边界
  p.setPen(QColor(42, 58, 84));
  p.setBrush(Qt::NoBrush);
  p.drawRect(rect().adjusted(0, 0, -1, -1));
}

void AuthDialog::mousePressEvent(QMouseEvent *event)
{
  if (m_titleBar && m_titleBar->geometry().contains(event->pos()) && event->button() == Qt::LeftButton) {
    m_dragging = true;
    m_dragStart = event->pos();
    event->accept();
    return;
  }
  QDialog::mousePressEvent(event);
}

void AuthDialog::mouseMoveEvent(QMouseEvent *event)
{
  if (m_dragging && (event->buttons() & Qt::LeftButton)) {
    move(pos() + event->pos() - m_dragStart);
    event->accept();
    return;
  }
  QDialog::mouseMoveEvent(event);
}

void AuthDialog::mouseReleaseEvent(QMouseEvent *event)
{
  if (m_dragging) {
    m_dragging = false;
    event->accept();
    return;
  }
  QDialog::mouseReleaseEvent(event);
}

void AuthDialog::buildUi()
{
  setWindowTitle(QStringLiteral("七谷智能 · 账号登录"));
  // 无边框：去掉 Windows 原生白色标题栏，整体深空渐变皮肤
  setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
  setAttribute(Qt::WA_TranslucentBackground, false);
  setModal(true);
  setFixedSize(400, 436);
  setStyleSheet(QStringLiteral("QDialog { background: %1; }").arg(kBgDeep));

  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  // ---------- 自绘标题栏（深空渐变，与主界面一致）----------
  m_titleBar = new QWidget(this);
  m_titleBar->setFixedHeight(36);
  m_titleBar->setStyleSheet(QStringLiteral("QWidget { background: transparent; }"));
  auto *tb = new QHBoxLayout(m_titleBar);
  tb->setContentsMargins(14, 0, 8, 0);
  tb->setSpacing(8);
  auto *tbTitle = new QLabel(QStringLiteral("七谷智能 · 账号登录"), m_titleBar);
  tbTitle->setStyleSheet(QStringLiteral("color: #C9DCF0; font-size: 11px; background: transparent;"));
  tb->addWidget(tbTitle);
  tb->addStretch(1);
  auto *btnClose = new QPushButton(QStringLiteral("✕"), m_titleBar);
  btnClose->setObjectName(QStringLiteral("authClose"));
  btnClose->setCursor(Qt::PointingHandCursor);
  btnClose->setStyleSheet(QStringLiteral(
      "QPushButton#authClose { color: #8FA6C4; background: transparent; border: none;"
      " font-size: 13px; padding: 4px 8px; }"
      "QPushButton#authClose:hover { color: #FF6B7A; background: rgba(255,107,122,0.15); border-radius: 4px; }"
  ));
  btnClose->setToolTip(QStringLiteral("关闭"));
  tb->addWidget(btnClose);
  connect(btnClose, &QPushButton::clicked, this, &QDialog::reject);
  root->addWidget(m_titleBar);

  // ---------- 顶部品牌区（透明，星空背景透出）----------
  auto *banner = new QFrame(this);
  banner->setFixedHeight(92);
  banner->setStyleSheet(QStringLiteral("QFrame { background: transparent; }"));
  auto *bl = new QVBoxLayout(banner);
  bl->setContentsMargins(24, 12, 24, 6);
  bl->setSpacing(4);

  // logo 与标题同一行：logo 在前，标题在后
  auto *brandRow = new QHBoxLayout();
  brandRow->setContentsMargins(0, 0, 0, 0);
  brandRow->setSpacing(10);
  // 双山峰品牌 logo（带四周青蓝光边，与主界面左上角同款）
  auto *logo = new MountainLogo(banner);
  logo->setFixedSize(44, 44);
  brandRow->addWidget(logo, 0, Qt::AlignVCenter);

  auto *title = new QLabel(QStringLiteral("七谷智能"), banner);
  QFont tf = title->font();
  tf.setPointSize(16);
  tf.setBold(true);
  title->setFont(tf);
  title->setStyleSheet(QStringLiteral("color: %1;").arg(kTextMain));
  brandRow->addWidget(title, 0, Qt::AlignVCenter);
  brandRow->addStretch(1);
  bl->addLayout(brandRow);

  auto *sub = new QLabel(QStringLiteral("跨屏协作，从登录开始"), banner);
  sub->setStyleSheet(QStringLiteral("color: %1; font-size: 11px;").arg(kTextSub));
  bl->addWidget(sub);
  root->addWidget(banner);

  // ---------- 卡片区（半透明深色玻璃）----------
  auto *card = new QFrame(this);
  card->setStyleSheet(QStringLiteral(
      "QFrame {"
      "  background: rgba(16,28,49,0.92);"
      "  border: 1px solid #243450;"
      "  border-radius: 14px;"
      "}"
  ));
  auto *cl = new QVBoxLayout(card);
  cl->setContentsMargins(26, 12, 26, 14);
  cl->setSpacing(8);

  // 登录 / 注册 切换按钮
  auto *tabRow = new QHBoxLayout();
  tabRow->setSpacing(6);
  auto *toLogin = new QPushButton(QStringLiteral("登录"), card);
  auto *toRegister = new QPushButton(QStringLiteral("注册"), card);
  toLogin->setFlat(true);
  toRegister->setFlat(true);
  toLogin->setCursor(Qt::PointingHandCursor);
  toRegister->setCursor(Qt::PointingHandCursor);
  const auto tabStyle = QStringLiteral(
      "QPushButton { color: %1; font-size: 13px; font-weight: 600; padding: 5px 18px;"
      " border-bottom: 2px solid transparent; background: transparent; }"
      "QPushButton:checked { color: %2; border-bottom: 2px solid %2; }"
  ).arg(kTextSub, kAccent);
  toLogin->setStyleSheet(tabStyle);
  toRegister->setStyleSheet(tabStyle);
  toLogin->setCheckable(true);
  toRegister->setCheckable(true);
  toLogin->setChecked(true);
  tabRow->addStretch();
  tabRow->addWidget(toLogin);
  tabRow->addWidget(toRegister);
  tabRow->addStretch();
  cl->addLayout(tabRow);

  connect(toLogin, &QPushButton::clicked, this, &AuthDialog::switchToLogin);
  connect(toRegister, &QPushButton::clicked, this, &AuthDialog::switchToRegister);
  m_toLogin = toLogin;
  m_toRegister = toRegister;

  m_stack = new QStackedWidget(card);
  m_stack->setStyleSheet(QStringLiteral("QStackedWidget { background: transparent; }"));
  cl->addWidget(m_stack);

  // ===== 登录页 =====
  m_loginPage = new QWidget(m_stack);
  m_loginPage->setStyleSheet(QStringLiteral("QWidget { background: transparent; }"));
  auto *ll = new QVBoxLayout(m_loginPage);
  ll->setContentsMargins(0, 2, 0, 0);
  ll->setSpacing(8);

  m_loginEmail = new QLineEdit(m_loginPage);
  m_loginEmail->setPlaceholderText(QStringLiteral("邮箱"));
  m_loginEmail->setStyleSheet(kFieldStyle);
  ll->addWidget(m_loginEmail);

  m_loginPwd = new QLineEdit(m_loginPage);
  m_loginPwd->setPlaceholderText(QStringLiteral("密码"));
  m_loginPwd->setEchoMode(QLineEdit::Password);
  m_loginPwd->setStyleSheet(kFieldStyle);
  ll->addWidget(m_loginPwd);

  m_savePwd = new QCheckBox(QStringLiteral("保存密码（下次自动填入，仍需点登录）"), m_loginPage);
  m_savePwd->setChecked(false);
  m_savePwd->setStyleSheet(QStringLiteral(
      "QCheckBox { color: %1; font-size: 11px; spacing: 6px; }"
      "QCheckBox::indicator { width: 13px; height: 13px; border-radius: 3px;"
      " border: 1px solid #3A4E6B; background: rgba(18,30,52,0.9); }"
      "QCheckBox::indicator:checked { background: %2; border-color: %2; }"
  ).arg(kTextSub, kAccent));
  ll->addWidget(m_savePwd);

  m_loginBtn = new QPushButton(QStringLiteral("登 录"), m_loginPage);
  m_loginBtn->setStyleSheet(kPrimaryBtnStyle);
  m_loginBtn->setCursor(Qt::PointingHandCursor);
  m_loginBtn->setFixedHeight(36);
  ll->addWidget(m_loginBtn);
  connect(m_loginBtn, &QPushButton::clicked, this, &AuthDialog::onLoginClicked);

  // 自动登录倒计时中的「取消」按钮：默认隐藏，仅当有保存凭证启动倒数时显示
  m_cancelAutoBtn = new QPushButton(QStringLiteral("取消自动登录"), m_loginPage);
  m_cancelAutoBtn->setStyleSheet(kGhostBtnStyle);
  m_cancelAutoBtn->setCursor(Qt::PointingHandCursor);
  m_cancelAutoBtn->setFixedHeight(30);
  m_cancelAutoBtn->setVisible(false);
  ll->addWidget(m_cancelAutoBtn);
  connect(m_cancelAutoBtn, &QPushButton::clicked, this, &AuthDialog::cancelAutoLogin);

  m_stack->addWidget(m_loginPage);

  // ===== 注册页 =====
  m_registerPage = new QWidget(m_stack);
  m_registerPage->setStyleSheet(QStringLiteral("QWidget { background: transparent; }"));
  auto *rl = new QVBoxLayout(m_registerPage);
  rl->setContentsMargins(0, 2, 0, 0);
  rl->setSpacing(7);

  m_regEmail = new QLineEdit(m_registerPage);
  m_regEmail->setPlaceholderText(QStringLiteral("邮箱（作为账号）"));
  m_regEmail->setStyleSheet(kFieldStyle);
  rl->addWidget(m_regEmail);

  m_regPwd = new QLineEdit(m_registerPage);
  m_regPwd->setPlaceholderText(QStringLiteral("密码（至少 6 位）"));
  m_regPwd->setEchoMode(QLineEdit::Password);
  m_regPwd->setStyleSheet(kFieldStyle);
  rl->addWidget(m_regPwd);

  m_regConfirm = new QLineEdit(m_registerPage);
  m_regConfirm->setPlaceholderText(QStringLiteral("确认密码"));
  m_regConfirm->setEchoMode(QLineEdit::Password);
  m_regConfirm->setStyleSheet(kFieldStyle);
  rl->addWidget(m_regConfirm);

  auto *codeRow = new QHBoxLayout();
  codeRow->setSpacing(8);
  m_regCode = new QLineEdit(m_registerPage);
  m_regCode->setPlaceholderText(QStringLiteral("邮箱验证码"));
  m_regCode->setStyleSheet(kFieldStyle);
  m_sendCodeBtn = new QPushButton(QStringLiteral("获取验证码"), m_registerPage);
  m_sendCodeBtn->setStyleSheet(kGhostBtnStyle);
  m_sendCodeBtn->setCursor(Qt::PointingHandCursor);
  codeRow->addWidget(m_regCode, 1);
  codeRow->addWidget(m_sendCodeBtn);
  rl->addLayout(codeRow);

  m_regBtn = new QPushButton(QStringLiteral("注 册"), m_registerPage);
  m_regBtn->setStyleSheet(kPrimaryBtnStyle);
  m_regBtn->setCursor(Qt::PointingHandCursor);
  m_regBtn->setFixedHeight(36);
  rl->addWidget(m_regBtn);
  connect(m_regBtn, &QPushButton::clicked, this, &AuthDialog::onRegisterClicked);
  connect(m_sendCodeBtn, &QPushButton::clicked, this, &AuthDialog::onSendCodeClicked);

  m_stack->addWidget(m_registerPage);

  // ---------- 提示行（单行，不撑高）----------
  m_hint = new QLabel(card);
  m_hint->setAlignment(Qt::AlignCenter);
  m_hint->setStyleSheet(QStringLiteral("color: %1; font-size: 11px;").arg(kTextSub));
  m_hint->setText(QStringLiteral("账号由七谷云端校验，登录后方可使用"));
  cl->addWidget(m_hint);

  root->addWidget(card, 1);
}

void AuthDialog::onTermChanged(int)
{
  // 预留：用户协议勾选状态联动（当前版本未启用协议勾选框）
}

void AuthDialog::switchToLogin()
{
  m_stack->setCurrentWidget(m_loginPage);
  if (m_toLogin) m_toLogin->setChecked(true);
  if (m_toRegister) m_toRegister->setChecked(false);
  showHint(QStringLiteral("账号由七谷云端校验，登录后方可使用"), true);
}

void AuthDialog::switchToRegister()
{
  stopAutoLoginCountdown(); // 切到注册页：取消自动登录，避免后台自动提交
  m_stack->setCurrentWidget(m_registerPage);
  if (m_toLogin) m_toLogin->setChecked(false);
  if (m_toRegister) m_toRegister->setChecked(true);
  showHint(QStringLiteral("注册需邮箱验证码验证"), true);
}

void AuthDialog::showHint(const QString &text, bool ok)
{
  m_hint->setText(text);
  m_hint->setStyleSheet(
      QStringLiteral("color: %1; font-size: 11px;").arg(ok ? kTextSub : kErr)
  );
}

void AuthDialog::setBusy(bool busy)
{
  m_busy = busy;
  m_loginBtn->setDisabled(busy);
  m_regBtn->setDisabled(busy);
  m_sendCodeBtn->setDisabled(busy);
  if (busy)
    showHint(QStringLiteral("正在连接云端，请稍候…"), true);
}

void AuthDialog::startAutoLoginCountdown()
{
  // 仅当有保存凭证（账号+密码已预填）时才倒数；无凭证保持手动登录。
  if (m_loginEmail->text().trimmed().isEmpty() || m_loginPwd->text().isEmpty())
    return;

  m_autoLoginLeft = 6;
  m_autoLoginFired = false;
  if (m_cancelAutoBtn)
    m_cancelAutoBtn->setVisible(true);

  if (!m_autoLoginTimer) {
    m_autoLoginTimer = new QTimer(this);
    m_autoLoginTimer->setInterval(1000);
    connect(m_autoLoginTimer, &QTimer::timeout, this, &AuthDialog::onAutoLoginTick);
  }
  showHint(QStringLiteral("%1 秒后自动登录，点「取消」中止").arg(m_autoLoginLeft), true);
  m_autoLoginTimer->start();
}

void AuthDialog::stopAutoLoginCountdown()
{
  if (m_autoLoginTimer)
    m_autoLoginTimer->stop();
  if (m_cancelAutoBtn)
    m_cancelAutoBtn->setVisible(false);
}

void AuthDialog::onAutoLoginTick()
{
  // 用户已手动开始登录或本次已触发：不再重复提交
  if (m_busy || m_autoLoginFired)
    return;

  --m_autoLoginLeft;
  if (m_autoLoginLeft > 0) {
    showHint(QStringLiteral("%1 秒后自动登录，点「取消」中止").arg(m_autoLoginLeft), true);
    return;
  }

  // 归零：标记已触发，停止倒计时，走与手动登录完全相同的提交链路
  m_autoLoginFired = true;
  stopAutoLoginCountdown();
  onLoginClicked();
}

void AuthDialog::cancelAutoLogin()
{
  stopAutoLoginCountdown();
  showHint(QStringLiteral("已取消自动登录，请手动登录"), true);
}

void AuthDialog::onSendCodeClicked()
{
  const auto email = m_regEmail->text().trimmed();
  if (!validEmail(email)) {
    showHint(QStringLiteral("请先填写正确的邮箱"), false);
    return;
  }
  setBusy(true);
  m_client->sendCode(email);
}

void AuthDialog::onSendCodeFinished(const CloudAuthClient::SendCodeResult &result)
{
  setBusy(false);
  if (!result.ok) {
    showHint(QStringLiteral("验证码发送失败：") + result.message, false);
    return;
  }
  m_verificationId = result.verificationId;
  m_isExistingUser = result.isExistingUser;
  showHint(QStringLiteral("验证码已发送，请查收邮件"), true);
  m_regCode->setFocus();
}

void AuthDialog::onAuthFinished(const CloudAuthClient::AuthResult &result)
{
  setBusy(false);
  if (!result.ok) {
    showHint(QStringLiteral("校验失败：") + result.message, false);
    return;
  }
  // 「保存密码」：勾选则加密保存凭证，取消勾选则清除
  if (m_savePwd && m_savePwd->isChecked())
    m_client->saveCredentials(m_loginEmail->text().trimmed(), m_loginPwd->text());
  else
    m_client->clearSavedCredentials();

  m_account = result.email.isEmpty() ? m_loginEmail->text().trimmed() : result.email;
  accept();
}

bool AuthDialog::validateLogin(QString &outEmail, QString &outPwd)
{
  outEmail = m_loginEmail->text().trimmed();
  outPwd = m_loginPwd->text();
  if (!validEmail(outEmail)) {
    showHint(QStringLiteral("请输入正确的邮箱地址"), false);
    return false;
  }
  if (outPwd.isEmpty()) {
    showHint(QStringLiteral("请输入密码"), false);
    return false;
  }
  return true;
}

bool AuthDialog::validateRegister(QString &outEmail, QString &outPwd, QString &outConfirm)
{
  outEmail = m_regEmail->text().trimmed();
  outPwd = m_regPwd->text();
  outConfirm = m_regConfirm->text();
  if (!validEmail(outEmail)) {
    showHint(QStringLiteral("请输入正确的邮箱地址"), false);
    return false;
  }
  if (outPwd.length() < 6) {
    showHint(QStringLiteral("密码至少 6 位"), false);
    return false;
  }
  if (outPwd != outConfirm) {
    showHint(QStringLiteral("两次输入的密码不一致"), false);
    return false;
  }
  return true;
}

void AuthDialog::onLoginClicked()
{
  stopAutoLoginCountdown(); // 无论手动还是倒计时触发，开始登录后都不再倒数
  QString email, pwd;
  if (!validateLogin(email, pwd))
    return;
  setBusy(true);
  m_client->signInWithPassword(email, pwd);
}

void AuthDialog::onRegisterClicked()
{
  QString email, pwd, confirm;
  if (!validateRegister(email, pwd, confirm))
    return;
  if (m_verificationId.isEmpty()) {
    showHint(QStringLiteral("请先获取邮箱验证码"), false);
    return;
  }
  const auto code = m_regCode->text().trimmed();
  if (code.isEmpty()) {
    showHint(QStringLiteral("请输入邮箱验证码"), false);
    return;
  }
  setBusy(true);
  // isExistingUser 为 true 时走"验码登录"，密码参数在客户端内部会被忽略
  m_client->verifyAndSignIn(email, m_verificationId, m_isExistingUser, code, pwd);
}
