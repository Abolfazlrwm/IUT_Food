#ifndef CHECKOUTDIALOG_H
#define CHECKOUTDIALOG_H

#include <QDialog>
#include <QJsonObject>

class QDateTimeEdit;
class QCheckBox;
class ShoppingCart;
class DataBaseHandler;

namespace Ui {
class CheckoutDialog;
}

/*!
 * Modal order summary shown right before the payment is confirmed.
 *
 * v2 additions: coupon codes and wallet payment. The server validates
 * coupons and the authoritative wallet balance during atomic checkout.
 *
 * v2.18: receipt layout (lines, subtotal, discount, payable total), the
 * coupon is previewed with the server's read-only `validate_coupon`
 * command (it used to be sent blind - the user only learnt whether the
 * code worked after paying), and payment is chosen with two option cards
 * that show the wallet balance and warn when it does not cover the total.
 *
 * v2.11 addition: an optional pickup-slot reservation ("رزرو برای زمان
 * دیگر") with a calendar picker clamped to the same rules the server
 * enforces - at least 30 minutes ahead, at most a week out.
 */
class CheckoutDialog : public QDialog
{
    Q_OBJECT
public:
    explicit CheckoutDialog(ShoppingCart *cart, int userId, DataBaseHandler *dbHandler,
                            QWidget *parent = nullptr);
    ~CheckoutDialog() override;

    double finalTotal() const;
    QString couponCode() const { return m_couponCode; }
    int couponId() const { return m_couponId; }
    double discount() const { return m_discount; }
    //! "cash" or "wallet"
    QString paymentMethod() const;
    //! Canonical "yyyy-MM-ddTHH:mm" when the order is a scheduled
    //! reservation, empty for the ordinary order-now flow.
    QString scheduledForIso() const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void onApplyCoupon();
    void refreshTotals();
    void onScheduleToggled(bool checked);
    //! v2.18: the server's `validate_coupon` / `get_wallet_balance` answers.
    void onServerJson(const QJsonObject &message);

private:
    void setCouponState(const QString &message, bool ok);
    void clearCoupon();
    void interruptPreview();

    Ui::CheckoutDialog *ui;
    DataBaseHandler *m_dbHandler;
    int m_userId;
    double m_baseTotal = 0.0;
    double m_discount = 0.0;
    int m_couponId = -1;
    QString m_couponCode;
    bool m_couponPending = false;
    QString m_previewId;
    double m_walletBalance = -1.0; //!< last known (server first, local cache otherwise)
    class QCheckBox *m_scheduleCheck = nullptr;
    class QDateTimeEdit *m_scheduleEdit = nullptr;
};

#endif // CHECKOUTDIALOG_H
