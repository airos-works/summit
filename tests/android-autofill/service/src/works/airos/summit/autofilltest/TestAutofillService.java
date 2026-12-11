package works.airos.summit.autofilltest;

import android.app.assist.AssistStructure;
import android.os.CancellationSignal;
import android.service.autofill.AutofillService;
import android.service.autofill.Dataset;
import android.service.autofill.FillCallback;
import android.service.autofill.FillContext;
import android.service.autofill.FillRequest;
import android.service.autofill.FillResponse;
import android.service.autofill.SaveCallback;
import android.service.autofill.SaveInfo;
import android.service.autofill.SaveRequest;
import android.util.Log;
import android.util.Pair;
import android.view.View;
import android.view.ViewStructure;
import android.view.autofill.AutofillId;
import android.view.autofill.AutofillValue;
import android.widget.RemoteViews;

import java.util.List;

/**
 * Summit's test autofill service (#487): logs every node of the structures it gets (tag SummitAutofillTest: ids,
 * hints, HTML attributes, web domain and scheme, values) and offers one dataset, "Test login", which fills the user name
 * and password fields it found with fixed values (the user name names the web domain, so a test sees which origin the
 * structure had), and asks to save the password.
 */
public class TestAutofillService extends AutofillService {
    private static final String TAG = "SummitAutofillTest";

    private static final class Found {
        AutofillId username;
        AutofillId password;
        String domain = "";
        String scheme = "";
    }

    @Override
    public void onFillRequest(FillRequest request, CancellationSignal cancellation, FillCallback callback) {
        List<FillContext> contexts = request.getFillContexts();
        AssistStructure structure = contexts.get(contexts.size() - 1).getStructure();
        Found found = new Found();
        Log.i(TAG, "FILL request flags=" + request.getFlags() + " windows=" + structure.getWindowNodeCount());
        walk(structure, found, "FILL");
        Log.i(TAG, "FILL found domain=" + found.scheme + "://" + found.domain + " username=" + found.username +
                       " password=" + found.password);
        if (found.username == null && found.password == null) {
            callback.onSuccess(null);
            return;
        }
        RemoteViews presentation = new RemoteViews(getPackageName(), android.R.layout.simple_list_item_1);
        presentation.setTextViewText(android.R.id.text1, "Test login for " + found.domain);
        Dataset.Builder dataset = new Dataset.Builder(presentation);
        if (found.username != null)
            dataset.setValue(found.username, AutofillValue.forText("user@" + found.domain));
        if (found.password != null)
            dataset.setValue(found.password, AutofillValue.forText("S3cret-" + found.domain));
        FillResponse.Builder response = new FillResponse.Builder().addDataset(dataset.build());
        if (found.password != null) {
            SaveInfo.Builder save = new SaveInfo.Builder(
                SaveInfo.SAVE_DATA_TYPE_PASSWORD | SaveInfo.SAVE_DATA_TYPE_USERNAME, new AutofillId[] {found.password});
            if (found.username != null)
                save.setOptionalIds(new AutofillId[] {found.username});
            response.setSaveInfo(save.build());
        }
        callback.onSuccess(response.build());
    }

    @Override
    public void onSaveRequest(SaveRequest request, SaveCallback callback) {
        List<FillContext> contexts = request.getFillContexts();
        AssistStructure structure = contexts.get(contexts.size() - 1).getStructure();
        Found found = new Found();
        walk(structure, found, "SAVE");
        Log.i(TAG, "SAVE domain=" + found.scheme + "://" + found.domain);
        callback.onSuccess();
    }

    private void walk(AssistStructure structure, Found found, String what) {
        for (int i = 0; i < structure.getWindowNodeCount(); i++)
            walk(structure.getWindowNodeAt(i).getRootViewNode(), found, what, 0, "", "");
    }

    private void walk(AssistStructure.ViewNode node, Found found, String what, int depth, String domain, String scheme) {
        if (node.getWebDomain() != null) {
            domain = node.getWebDomain();
            scheme = node.getWebScheme() != null ? node.getWebScheme() : "";
        }
        String[] hints = node.getAutofillHints();
        ViewStructure.HtmlInfo html = node.getHtmlInfo();
        boolean interesting = hints != null || html != null || node.getWebDomain() != null;
        if (interesting) {
            StringBuilder line = new StringBuilder(what).append(" node depth=").append(depth)
                .append(" id=").append(node.getAutofillId())
                .append(" class=").append(node.getClassName())
                .append(" webDomain=").append(node.getWebDomain())
                .append(" webScheme=").append(node.getWebScheme())
                .append(" inputType=0x").append(Integer.toHexString(node.getInputType()))
                .append(" hints=").append(hints != null ? String.join(",", hints) : "")
                .append(" focused=").append(node.isFocused())
                .append(" type=").append(node.getAutofillType());
            if (html != null) {
                line.append(" html=").append(html.getTag());
                List<Pair<String, String>> attributes = html.getAttributes();
                if (attributes != null) {
                    for (Pair<String, String> attribute : attributes)
                        line.append(' ').append(attribute.first).append('=').append(attribute.second);
                }
            }
            AutofillValue value = node.getAutofillValue();
            if (value != null && value.isText())
                line.append(" value='").append(value.getTextValue()).append('\'');
            line.append(" rect=").append(node.getLeft()).append(',').append(node.getTop()).append(' ')
                .append(node.getWidth()).append('x').append(node.getHeight());
            Log.i(TAG, line.toString());
        }
        if (hints != null && node.getAutofillId() != null) {
            for (String hint : hints) {
                if (hint.equals(View.AUTOFILL_HINT_PASSWORD) && found.password == null) {
                    found.password = node.getAutofillId();
                    found.domain = domain;
                    found.scheme = scheme;
                } else if ((hint.equals(View.AUTOFILL_HINT_USERNAME) || hint.equals(View.AUTOFILL_HINT_EMAIL_ADDRESS)) &&
                           found.username == null) {
                    found.username = node.getAutofillId();
                    if (found.domain.isEmpty()) {
                        found.domain = domain;
                        found.scheme = scheme;
                    }
                }
            }
        }
        for (int i = 0; i < node.getChildCount(); i++)
            walk(node.getChildAt(i), found, what, depth + 1, domain, scheme);
    }
}
