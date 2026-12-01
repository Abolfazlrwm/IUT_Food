#ifndef CHECKOUTDIALOG_H
#define CHECKOUTDIALOG_H

#include <QDialog>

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
 * v2 additions: coupon codes (validated live against the coupons table)
 * and wallet payment with a visible balance check - the OK button stays
 * disabled while the wallet cannot cover the discounted total.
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

    QString couponCode() const { return m_couponCode; }
    int couponId() const { return m_couponId; }
    double discount() const { return m_discount; }
    //! "cash" or "wallet"
    QString paymentMethod() const;
    //! Canonical "yyyy-MM-ddTHH:mm" when the order is a scheduled
    //! reservation, empty for the ordinary order-now flow.
    QString scheduledForIso() const;

private slots:
    void onApplyCoupon();
    void refreshTotals();
    void onScheduleToggled(bool checked);

private:
    double finalTotal() const;

    Ui::CheckoutDialog *ui;
    DataBaseHandler *m_dbHandler;
    int m_userId;
    double m_baseTotal = 0.0;
    double m_discount = 0.0;
    int m_couponId = -1;
    QString m_couponCode;
    class QCheckBox *m_scheduleCheck = nullptr;
    class QDateTimeEdit *m_scheduleEdit = nullptr;
};

#endif // CHECKOUTDIALOG_H
